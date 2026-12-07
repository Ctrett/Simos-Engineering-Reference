import 'dart:convert';
import 'dart:typed_data';

import 'bytes.dart';

/// BLE GATT identifiers (protocol.md section 2).
class HaloUuids {
  static const service = '6b1a0001-2b5e-4a46-9d1c-1f5d4c8a0000';
  static const info = '6b1a0002-2b5e-4a46-9d1c-1f5d4c8a0000';
  static const live = '6b1a0003-2b5e-4a46-9d1c-1f5d4c8a0000';
  static const cmd = '6b1a0004-2b5e-4a46-9d1c-1f5d4c8a0000';
  static const bulk = '6b1a0005-2b5e-4a46-9d1c-1f5d4c8a0000';
}

/// Max ESP-NOW DATA values (protocol.md: 39). Over BLE the limit is the MTU.
const maxDataValuesEspNow = 39;

/// One sample: wire channel id + value in base units. NaN = not available.
class ChannelValue {
  final int channel;
  final double value;
  const ChannelValue(this.channel, this.value);

  @override
  bool operator ==(Object other) =>
      other is ChannelValue &&
      other.channel == channel &&
      (other.value == value || (other.value.isNaN && value.isNaN));

  @override
  int get hashCode => Object.hash(channel, value.isNaN ? 0 : value);

  @override
  String toString() => 'ChannelValue(0x${channel.toRadixString(16)}, $value)';
}

/// `DATA` payload / `live` notification: `count u8` + count × (`u16 ch`, `f32 value`).
class DataPayload {
  static Uint8List encode(List<ChannelValue> values) {
    if (values.length > 255) throw ArgumentError('max 255 values');
    final w = ByteWriter()..u8(values.length);
    for (final v in values) {
      w.u16(v.channel);
      w.f32(v.value);
    }
    return w.toBytes();
  }

  static List<ChannelValue> decode(Uint8List data) {
    final r = ByteReader(data);
    final n = r.u8();
    if (r.remaining < n * 6) {
      throw FormatException('DATA: count $n but ${r.remaining} bytes');
    }
    return [for (var i = 0; i < n; i++) ChannelValue(r.u16(), r.f32())];
  }

  /// Max values that fit in one notification for the given ATT MTU.
  static int maxValuesForMtu(int mtu) => ((mtu - 3 - 1) ~/ 6).clamp(1, 255);
}

/// ESP-NOW 12-byte header (protocol.md 1). Only used by tests/tools in the app.
class EspNowHeader {
  static const magic0 = 0x48; // 'H'
  static const magic1 = 0x4C; // 'L'
  static const version = 2;
  final int type;
  final int networkId;
  final int deviceId; // 24-bit
  final int seq;
  const EspNowHeader(this.type, this.networkId, this.deviceId, this.seq);

  Uint8List encode() {
    final w = ByteWriter()
      ..u8(magic0)
      ..u8(magic1)
      ..u8(version)
      ..u8(type)
      ..u32(networkId)
      ..u8(deviceId & 0xFF)
      ..u8((deviceId >> 8) & 0xFF)
      ..u8((deviceId >> 16) & 0xFF)
      ..u8(seq);
    return w.toBytes();
  }

  static EspNowHeader decode(Uint8List b) {
    final r = ByteReader(b);
    if (r.u8() != magic0 || r.u8() != magic1) {
      throw const FormatException('bad magic');
    }
    if (r.u8() != version) throw const FormatException('bad version');
    final type = r.u8();
    final net = r.u32();
    final id = r.u8() | (r.u8() << 8) | (r.u8() << 16);
    return EspNowHeader(type, net, id, r.u8());
  }
}

/// Command ops (protocol.md, `cmd` framing).
enum Op {
  info(0x01),
  list(0x02),
  read(0x03),
  writeBegin(0x04),
  writeEnd(0x05),
  delete(0x06),
  get(0x07),
  set(0x08),
  live(0x09),
  otaBegin(0x0A),
  otaEnd(0x0B),
  reboot(0x0C),
  relay(0x0D),
  pair(0x0E),
  event(0x0F);

  final int code;
  const Op(this.code);
  static Op? fromCode(int c) {
    for (final o in values) {
      if (o.code == c) return o;
    }
    return null;
  }
}

enum CmdStatus {
  ok(0),
  unknownOp(1),
  badArgs(2),
  notFound(3),
  busy(4),
  ioError(5),
  verifyFailed(6);

  final int code;
  const CmdStatus(this.code);
  static CmdStatus fromCode(int c) =>
      values.firstWhere((s) => s.code == c, orElse: () => ioError);
}

class CmdRequest {
  final Op op;
  final int req;
  final Uint8List payload;
  CmdRequest(this.op, this.req, [Uint8List? payload])
      : payload = payload ?? Uint8List(0);

  Uint8List encode() => (ByteWriter()
        ..u8(op.code)
        ..u8(req & 0xFF)
        ..bytes(payload))
      .toBytes();

  static CmdRequest decode(Uint8List b) {
    final r = ByteReader(b);
    final code = r.u8();
    final op = Op.fromCode(code);
    if (op == null) throw FormatException('unknown op $code');
    return CmdRequest(op, r.u8(), Uint8List.fromList(r.rest()));
  }
}

class CmdResponse {
  final int opCode; // without the 0x80 bit
  final int req;
  final CmdStatus status;
  final Uint8List payload;
  CmdResponse(this.opCode, this.req, this.status, [Uint8List? payload])
      : payload = payload ?? Uint8List(0);

  Op? get op => Op.fromCode(opCode);
  bool get ok => status == CmdStatus.ok;
  String get text => utf8.decode(payload, allowMalformed: true);
  dynamic get json => jsonDecode(text);

  Uint8List encode() => (ByteWriter()
        ..u8(opCode | 0x80)
        ..u8(req)
        ..u8(status.code)
        ..bytes(payload))
      .toBytes();

  static CmdResponse decode(Uint8List b) {
    final r = ByteReader(b);
    final op = r.u8();
    if (op & 0x80 == 0) throw const FormatException('not a response');
    return CmdResponse(op & 0x7F, r.u8(), CmdStatus.fromCode(r.u8()),
        Uint8List.fromList(r.rest()));
  }
}

/// Builders/parsers for each op's request payload.
class Payloads {
  static Uint8List path(String p) => Uint8List.fromList(utf8.encode(p));

  static Uint8List read(int offset, int length, String path) => (ByteWriter()
        ..u32(offset)
        ..u32(length)
        ..utf8String(path))
      .toBytes();

  static ({int offset, int length, String path}) parseRead(Uint8List b) {
    final r = ByteReader(b);
    return (
      offset: r.u32(),
      length: r.u32(),
      path: utf8.decode(r.rest()),
    );
  }

  static Uint8List writeBegin(int size, int crc32, String path) => (ByteWriter()
        ..u32(size)
        ..u32(crc32)
        ..utf8String(path))
      .toBytes();

  static ({int size, int crc32, String path}) parseWriteBegin(Uint8List b) {
    final r = ByteReader(b);
    return (size: r.u32(), crc32: r.u32(), path: utf8.decode(r.rest()));
  }

  static Uint8List set(String key, Object? value) =>
      Uint8List.fromList([...utf8.encode(key), 0, ...utf8.encode(jsonEncode(value))]);

  static ({String key, dynamic value}) parseSet(Uint8List b) {
    final z = b.indexOf(0);
    if (z < 0) throw const FormatException('SET: no NUL');
    return (
      key: utf8.decode(b.sublist(0, z)),
      value: jsonDecode(utf8.decode(b.sublist(z + 1))),
    );
  }

  static Uint8List live(int rateHz, List<int> channels) {
    if (channels.length > 255) throw ArgumentError('max 255 channels');
    final w = ByteWriter()
      ..u8(rateHz.clamp(0, 255))
      ..u8(channels.length);
    for (final c in channels) {
      w.u16(c);
    }
    return w.toBytes();
  }

  static ({int rateHz, List<int> channels}) parseLive(Uint8List b) {
    final r = ByteReader(b);
    final rate = r.u8();
    final n = r.u8();
    return (rateHz: rate, channels: [for (var i = 0; i < n; i++) r.u16()]);
  }

  static Uint8List otaBegin(int size, List<int> sha256) {
    if (sha256.length != 32) throw ArgumentError('sha256 must be 32 bytes');
    return (ByteWriter()
          ..u32(size)
          ..bytes(sha256))
        .toBytes();
  }

  static ({int size, Uint8List sha256}) parseOtaBegin(Uint8List b) {
    final r = ByteReader(b);
    return (size: r.u32(), sha256: Uint8List.fromList(r.take(32)));
  }

  static Uint8List pair(int seconds) => Uint8List.fromList([seconds & 0xFF]);

  /// EVENT 1 PAGE / 4 SHIFT / 5 MARK etc. (ESP-NOW event payload).
  static Uint8List event(int event, [List<int> arg = const []]) =>
      Uint8List.fromList([event, ...arg]);
}

/// `bulk` chunk: `offset u32` + bytes. Flow-control notifications from the
/// device are just `offset u32`.
class BulkChunk {
  final int offset;
  final Uint8List data;
  const BulkChunk(this.offset, this.data);

  Uint8List encode() => (ByteWriter()
        ..u32(offset)
        ..bytes(data))
      .toBytes();

  static BulkChunk decode(Uint8List b) {
    final r = ByteReader(b);
    final off = r.u32();
    return BulkChunk(off, Uint8List.fromList(r.rest()));
  }

  /// protocol.md: "Chunk size = MTU − 3 − 8" (data bytes per chunk).
  static int chunkSizeForMtu(int mtu) => (mtu - 3 - 8).clamp(1, 1 << 16);

  /// Splits [data] into chunks for the given MTU, starting at [startOffset].
  static Iterable<BulkChunk> split(Uint8List data, int mtu,
      {int startOffset = 0}) sync* {
    final n = chunkSizeForMtu(mtu);
    for (var o = startOffset; o < data.length; o += n) {
      final e = (o + n < data.length) ? o + n : data.length;
      yield BulkChunk(o, Uint8List.sublistView(data, o, e));
    }
  }
}

/// Flow control numbers from protocol.md.
class BulkFlow {
  static const ackEvery = 16 * 1024;
  static const maxInFlight = 32 * 1024;
}

/// Parsed advertisement (name `Halo-<kind>-<id hex>`, manufacturer data
/// `0xFFFF` + `kind u8` + `network id u32`).
class HaloAdvert {
  static const companyId = 0xFFFF;
  final String name;
  final String kindName; // from the local name, e.g. "Gauge"
  final String idHex; // e.g. "3A41F2"
  final int? kind; // 1 hub, 2 gauge (manufacturer data)
  final int? networkId;

  const HaloAdvert(
      {required this.name,
      required this.kindName,
      required this.idHex,
      this.kind,
      this.networkId});

  String get networkHex =>
      networkId == null ? '' : networkId!.toRadixString(16).toUpperCase().padLeft(8, '0');

  static bool isHaloName(String name) => name.startsWith('Halo-');

  /// [manufacturerData] includes the 2-byte company id first (as Android
  /// and flutter_reactive_ble report it).
  static HaloAdvert? parse(String name, Uint8List manufacturerData) {
    if (!isHaloName(name)) return null;
    final parts = name.split('-');
    final kindName = parts.length > 1 ? parts[1] : '';
    final id = parts.length > 2 ? parts.sublist(2).join('-') : '';
    int? kind, net;
    if (manufacturerData.length >= 7) {
      final r = ByteReader(manufacturerData);
      final company = r.u16();
      if (company == companyId) {
        kind = r.u8();
        net = r.u32();
      }
    }
    return HaloAdvert(
        name: name, kindName: kindName, idHex: id, kind: kind, networkId: net);
  }

  static Uint8List encodeManufacturerData(int kind, int networkId) =>
      (ByteWriter()
            ..u16(companyId)
            ..u8(kind)
            ..u32(networkId))
          .toBytes();
}

/// The `info` characteristic / INFO response JSON.
class DeviceInfo {
  final Map<String, dynamic> raw;
  DeviceInfo(this.raw);

  factory DeviceInfo.parse(String json) =>
      DeviceInfo(Map<String, dynamic>.from(jsonDecode(json) as Map));

  String get kind => raw['kind']?.toString() ?? '?';
  String get id => raw['id']?.toString() ?? '';
  String get fw => raw['fw']?.toString() ?? '';
  String get board => raw['board']?.toString() ?? '';
  List<String> get caps =>
      (raw['caps'] as List?)?.map((e) => e.toString()).toList() ?? const [];
  String get network => raw['network']?.toString() ?? '';
  String get role => raw['role']?.toString() ?? '';
  String get name => raw['name']?.toString() ?? '';
  bool get isGauge => kind == 'gauge';
  bool get isHub => kind == 'hub';
  bool get isLeader => role == 'leader';

  String toJson() => jsonEncode(raw);
}

/// One LIST entry: `{"n":"log_0003.csv","s":123456,"t":1765000000}`.
class FileEntry {
  final String name;
  final int size;
  final int time; // unix seconds
  const FileEntry(this.name, this.size, this.time);

  factory FileEntry.fromJson(Map<String, dynamic> j) => FileEntry(
      j['n'].toString(), (j['s'] as num?)?.toInt() ?? 0, (j['t'] as num?)?.toInt() ?? 0);

  Map<String, dynamic> toJson() => {'n': name, 's': size, 't': time};

  static List<FileEntry> parseList(String json) => (jsonDecode(json) as List)
      .map((e) => FileEntry.fromJson(Map<String, dynamic>.from(e as Map)))
      .toList();

  DateTime get dateTime =>
      DateTime.fromMillisecondsSinceEpoch(time * 1000, isUtc: true);
}
