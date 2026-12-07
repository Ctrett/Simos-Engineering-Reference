import 'dart:async';
import 'dart:convert';
import 'dart:math' as math;
import 'dart:typed_data';

import 'package:crypto/crypto.dart' as crypto;

import '../gen/channels_gen.dart';
import '../protocol/bytes.dart';
import '../protocol/crc32.dart';
import '../protocol/derived.dart';
import '../protocol/log_csv.dart';
import '../protocol/packets.dart';
import 'link.dart';
import 'simulator.dart';

/// A simulated Halo device: the device side of protocol.md section 2,
/// speaking real bytes. Used by the demo mode and by the unit tests, so the
/// app's protocol client is exercised end to end without hardware.
class DemoDevice {
  final String id;
  final String kind; // gauge | hub
  String fw;
  final String role;
  final int networkId;
  final CarSimulator sim = CarSimulator();
  final Map<String, Uint8List> files = {};
  final Map<String, int> mtimes = {};
  final Map<String, dynamic> settings;
  final Stopwatch _clock = Stopwatch()..start();

  /// Throttle for bulk reads/writes so progress bars move (null = instant).
  int? bytesPerSecond;

  /// Test hook: corrupt the next READ range's data.
  bool corruptNextRead = false;

  DemoDevice({
    required this.id,
    this.kind = 'gauge',
    this.fw = '0.3.0',
    this.role = 'leader',
    this.networkId = 0xDE30A11C,
    String name = 'Demo gauge',
    Map<String, String> initialFiles = const {},
    this.bytesPerSecond,
  }) : settings = {
          'name': name,
          'units': {'pressure': 'psi', 'temp': 'f', 'speed': 'mph'},
          'screens': <String>[],
          'link_group': 1,
          'brightness': 200,
          'auto_dim': true,
          'alerts': [
            {'ch': 'oil_temp', 'warn': 120, 'crit': 130},
            {'ch': 'coolant', 'warn': 105, 'crit': 112},
            {'ch': 'iat', 'warn': 55, 'crit': 65},
            {'ch': 'batt', 'warn': 12.0, 'crit': 11.5}, // low limit: crit < warn
          ],
          'shift': {'rpm': [5800, 6000, 6200, 6400]},
          'log': {'hz': 20, 'auto': true, 'pre_s': 10},
          'mgauge_compat': false,
          'role': 'auto',
        } {
    initialFiles.forEach((p, s) => putFile(p, Uint8List.fromList(utf8.encode(s))));
    final screens = initialFiles.keys.where((p) => p.startsWith('/cfg/screens/')).toList();
    final order = ['boost', 'rpm', 'temps', 'lambda', 'timing', 'gmeter', 'perf', 'lap', 'status'];
    screens.sort((a, b) {
      int ix(String p) {
        final i = order.indexWhere((o) => p.endsWith('/$o.json'));
        return i < 0 ? 99 : i;
      }

      return ix(a).compareTo(ix(b));
    });
    settings['screens'] = screens;
  }

  double get now => _clock.elapsedMicroseconds / 1e6;

  Map<String, dynamic> get infoJson => {
        'kind': kind,
        'id': id,
        'fw': fw,
        'board': kind == 'gauge' ? 'ws-amoled-175' : 'esp32s3-devkit',
        'caps': kind == 'gauge' ? ['gps', 'sd', 'imu'] : ['can'],
        'network': networkId.toRadixString(16).toUpperCase().padLeft(8, '0'),
        'role': role,
        'name': settings['name'],
      };

  void putFile(String path, Uint8List data, [int? mtime]) {
    files[path] = data;
    mtimes[path] = mtime ?? DateTime.now().millisecondsSinceEpoch ~/ 1000;
  }

  List<FileEntry> list(String dir) {
    final d = dir.endsWith('/') ? dir : '$dir/';
    final out = <FileEntry>[];
    final seenDirs = <String>{};
    for (final p in files.keys) {
      if (!p.startsWith(d)) continue;
      final rest = p.substring(d.length);
      final slash = rest.indexOf('/');
      if (slash >= 0) {
        if (seenDirs.add(rest.substring(0, slash))) {
          out.add(FileEntry('${rest.substring(0, slash)}/', 0, 0));
        }
        continue;
      }
      out.add(FileEntry(rest, files[p]!.length, mtimes[p] ?? 0));
    }
    out.sort((a, b) => a.name.compareTo(b.name));
    return out;
  }

  /// Fills /logs with sample datalogs generated from the simulator.
  void addSampleLogs() {
    final t0 = DateTime.utc(2026, 12, 1, 18, 30, 12);
    putFile('/logs/log_0001.csv',
        Uint8List.fromList(utf8.encode(sampleLog(start: t0, seconds: 150, hz: 10))),
        t0.millisecondsSinceEpoch ~/ 1000);
    final t1 = DateTime.utc(2026, 12, 3, 7, 15, 44);
    putFile('/logs/log_0002.csv',
        Uint8List.fromList(utf8.encode(sampleLog(start: t1, seconds: 45, hz: 20, offset: 200))),
        t1.millisecondsSinceEpoch ~/ 1000);
    putFile(
        '/logs/perf.csv',
        Uint8List.fromList(utf8.encode('utc,run,time_s,trap_kmh\n'
            '2026-12-01T18:31:02Z,0-100,5.42,101.3\n'
            '2026-12-01T18:33:40Z,100-200,13.87,201.0\n'
            '2026-12-03T07:16:10Z,0-100,5.31,100.8\n')),
        t1.millisecondsSinceEpoch ~/ 1000);
  }

  static const logChannels = [
    'rpm', 'boost', 'boost_target', 'map', 'baro', 'lambda', 'lambda_target', 'ign', 'speed', 'pedal',
    'coolant', 'oil_temp', 'iat', 'knock1', 'knock2', 'knock3', 'knock4', 'gear', 'batt',
    'turbo_speed', 'wastegate', 'torque', 'g_lat', 'g_long',
  ];

  String sampleLog({required DateTime start, required int seconds, required int hz, double offset = 0}) {
    final chans = [for (final k in logChannels) Channels.byKey[k]!];
    final w = HaloLogWriter(channels: chans, device: id, fw: fw);
    final n = seconds * hz;
    for (var i = 0; i < n; i++) {
      final t = i / hz;
      final v = sim.valuesAt(t + offset);
      Derived.compute(v);
      final utc = start.add(Duration(microseconds: (t * 1e6).round())).toIso8601String();
      w.row(
        t: t,
        utc: utc,
        lat: v[Channels.gpsLat.id]!,
        lon: v[Channels.gpsLon.id]!,
        gpsKmh: v[Channels.gpsSpeed.id]!,
        values: {for (final c in chans) c.key: v[c.id] ?? double.nan},
        mark: (i == n ~/ 3 || i == (2 * n) ~/ 3) ? 'mark' : '',
      );
    }
    return w.toString();
  }

  /// Live values for [ids] at the current time (base units).
  List<ChannelValue> liveValues(List<int> ids) {
    final v = sim.valuesAt(now);
    return [for (final id in ids) ChannelValue(id, v[id] ?? double.nan)];
  }
}

/// [HaloLink] backed by a [DemoDevice] (no radio).
class DemoLink implements HaloLink {
  final DemoDevice device;
  @override
  final int mtu;
  final Duration latency;

  final _state = StreamController<LinkState>.broadcast();
  final _cmd = StreamController<Uint8List>.broadcast();
  final _live = StreamController<Uint8List>.broadcast();
  final _bulk = StreamController<Uint8List>.broadcast();
  LinkState _cur = LinkState.disconnected;
  Timer? _liveTimer;

  // Pending write (WRITE_BEGIN / OTA_BEGIN).
  String? _wPath;
  int _wSize = 0;
  int _wCrc = 0;
  Uint8List? _wSha;
  BytesBuilder? _wBuf;
  int _wLastAck = 0;

  DemoLink(this.device, {this.mtu = 247, this.latency = const Duration(milliseconds: 4)});

  @override
  String get id => 'demo-${device.id}';
  @override
  Stream<LinkState> get state => _state.stream;
  @override
  LinkState get currentState => _cur;
  @override
  Stream<Uint8List> get cmdNotifications => _cmd.stream;
  @override
  Stream<Uint8List> get liveNotifications => _live.stream;
  @override
  Stream<Uint8List> get bulkNotifications => _bulk.stream;

  void _setState(LinkState s) {
    _cur = s;
    _state.add(s);
  }

  @override
  Future<void> connect() async {
    _setState(LinkState.connecting);
    await Future<void>.delayed(latency * 20);
    _setState(LinkState.connected);
  }

  @override
  Future<void> disconnect() async {
    _liveTimer?.cancel();
    _liveTimer = null;
    _setState(LinkState.disconnected);
  }

  @override
  Future<Uint8List> readInfo() async =>
      Uint8List.fromList(utf8.encode(jsonEncode(device.infoJson)));

  void _respond(CmdRequest q, CmdStatus s, [List<int>? payload]) {
    if (_cur != LinkState.connected) return;
    _cmd.add(CmdResponse(q.op.code, q.req, s,
            payload == null ? null : Uint8List.fromList(payload))
        .encode());
  }

  List<int> _j(Object? o) => utf8.encode(jsonEncode(o));

  Future<void> _throttle(int bytes) async {
    final bps = device.bytesPerSecond;
    if (bps == null) {
      await Future<void>.delayed(Duration.zero);
    } else {
      await Future<void>.delayed(Duration(microseconds: bytes * 1000000 ~/ bps));
    }
  }

  @override
  Future<void> writeCmd(Uint8List data) async {
    if (_cur != LinkState.connected) throw StateError('not connected');
    final CmdRequest q;
    try {
      q = CmdRequest.decode(data);
    } catch (_) {
      // Unknown op: respond with status 1 using the raw op byte.
      if (data.length >= 2) {
        _cmd.add(CmdResponse(data[0], data[1], CmdStatus.unknownOp).encode());
      }
      return;
    }
    // Handle asynchronously, like a real device.
    unawaited(Future<void>.delayed(latency, () => _handle(q)));
  }

  Future<void> _handle(CmdRequest q) async {
    final d = device;
    try {
      switch (q.op) {
        case Op.info:
          _respond(q, CmdStatus.ok, _j(d.infoJson));
        case Op.list:
          _respond(q, CmdStatus.ok, _j(d.list(utf8.decode(q.payload)).map((e) => e.toJson()).toList()));
        case Op.read:
          final a = Payloads.parseRead(q.payload);
          final f = d.files[a.path];
          if (f == null) return _respond(q, CmdStatus.notFound);
          if (a.offset > f.length) return _respond(q, CmdStatus.badArgs);
          final end = math.min(f.length, a.offset + a.length);
          final range = Uint8List.fromList(f.sublist(a.offset, end));
          final crc = Crc32.of(range);
          if (d.corruptNextRead && range.isNotEmpty) {
            range[range.length ~/ 2] ^= 0xFF;
            d.corruptNextRead = false;
          }
          final n = BulkChunk.chunkSizeForMtu(mtu);
          for (var o = 0; o < range.length; o += n) {
            final e = math.min(range.length, o + n);
            _bulk.add(BulkChunk(a.offset + o, Uint8List.sublistView(range, o, e)).encode());
            if ((o ~/ n) % 16 == 15) await _throttle(n * 16);
          }
          _respond(q, CmdStatus.ok, (ByteWriter()..u32(crc)).toBytes());
        case Op.writeBegin:
          final a = Payloads.parseWriteBegin(q.payload);
          if (a.size > 4 * 1024 * 1024) return _respond(q, CmdStatus.badArgs);
          _wPath = a.path;
          _wSize = a.size;
          _wCrc = a.crc32;
          _wSha = null;
          _wBuf = BytesBuilder();
          _wLastAck = 0;
          _respond(q, CmdStatus.ok);
        case Op.otaBegin:
          final a = Payloads.parseOtaBegin(q.payload);
          _wPath = null;
          _wSize = a.size;
          _wSha = a.sha256;
          _wBuf = BytesBuilder();
          _wLastAck = 0;
          await Future<void>.delayed(latency * 10); // "erasing"
          _respond(q, CmdStatus.ok);
        case Op.writeEnd:
          final b = _wBuf?.toBytes();
          if (b == null || _wPath == null) return _respond(q, CmdStatus.badArgs);
          if (b.length != _wSize || Crc32.of(b) != _wCrc) {
            _wBuf = null;
            return _respond(q, CmdStatus.verifyFailed);
          }
          d.putFile(_wPath!, b);
          _wBuf = null;
          _respond(q, CmdStatus.ok);
        case Op.otaEnd:
          final b = _wBuf?.toBytes();
          if (b == null || _wSha == null) return _respond(q, CmdStatus.badArgs);
          final ok = b.length == _wSize && hex(crypto.sha256.convert(b).bytes) == hex(_wSha!);
          _wBuf = null;
          if (!ok) return _respond(q, CmdStatus.verifyFailed);
          final parts = d.fw.split('.');
          final patch = int.tryParse(parts.last) ?? 0;
          d.fw = [...parts.take(parts.length - 1), '${patch + 1}'].join('.');
          _respond(q, CmdStatus.ok);
        case Op.delete:
          final p = utf8.decode(q.payload);
          if (d.files.remove(p) == null) return _respond(q, CmdStatus.notFound);
          _respond(q, CmdStatus.ok);
        case Op.get:
          final k = utf8.decode(q.payload);
          if (!d.settings.containsKey(k)) return _respond(q, CmdStatus.notFound);
          _respond(q, CmdStatus.ok, _j(d.settings[k]));
        case Op.set:
          final a = Payloads.parseSet(q.payload);
          d.settings[a.key] = a.value;
          _respond(q, CmdStatus.ok);
        case Op.live:
          final a = Payloads.parseLive(q.payload);
          _liveTimer?.cancel();
          _liveTimer = null;
          if (a.channels.isNotEmpty && a.rateHz > 0) {
            final per = DataPayload.maxValuesForMtu(mtu);
            _liveTimer = Timer.periodic(Duration(microseconds: 1000000 ~/ a.rateHz), (_) {
              if (_cur != LinkState.connected) return;
              final vals = d.liveValues(a.channels);
              for (var i = 0; i < vals.length; i += per) {
                _live.add(DataPayload.encode(vals.sublist(i, math.min(vals.length, i + per))));
              }
            });
          }
          _respond(q, CmdStatus.ok);
        case Op.reboot:
        case Op.pair:
        case Op.event:
        case Op.relay:
          _respond(q, CmdStatus.ok);
      }
    } on FormatException {
      _respond(q, CmdStatus.badArgs);
    }
  }

  @override
  Future<void> writeBulk(Uint8List data) async {
    if (_cur != LinkState.connected) throw StateError('not connected');
    final buf = _wBuf;
    if (buf == null) return;
    final c = BulkChunk.decode(data);
    if (c.offset != buf.length) return; // out of order: dropped, CRC will fail
    buf.add(c.data);
    if (buf.length - _wLastAck >= BulkFlow.ackEvery || buf.length == _wSize) {
      _wLastAck = buf.length;
      final off = buf.length;
      await _throttle(BulkFlow.ackEvery);
      _bulk.add((ByteWriter()..u32(off)).toBytes());
    }
  }
}

/// Demo scanner: always lists a demo gauge and a demo hub on one network.
class DemoScanner implements HaloScanner {
  final Map<String, DemoDevice> devices;
  DemoScanner(this.devices);

  List<DiscoveredHalo> get discovered => [
        for (final d in devices.values)
          DiscoveredHalo(
            id: 'demo-${d.id}',
            demo: true,
            rssi: -42,
            advert: HaloAdvert.parse(
                'Halo-${d.kind == 'gauge' ? 'Gauge' : 'Hub'}-${d.id}',
                HaloAdvert.encodeManufacturerData(d.kind == 'gauge' ? 2 : 1, d.networkId))!,
          ),
      ];

  @override
  Stream<List<DiscoveredHalo>> scan() => Stream.value(discovered);

  @override
  HaloLink linkFor(DiscoveredHalo d) => DemoLink(devices[d.advert.idHex]!);
}
