import 'dart:async';
import 'dart:convert';
import 'dart:typed_data';

import 'package:crypto/crypto.dart' as crypto;

import '../protocol/crc32.dart';
import '../protocol/packets.dart';
import 'link.dart';

class HaloCmdException implements Exception {
  final Op op;
  final CmdStatus status;
  final String? detail;
  HaloCmdException(this.op, this.status, [this.detail]);
  @override
  String toString() =>
      '${op.name.toUpperCase()} failed: ${status.name}${detail == null ? '' : ' ($detail)'}';
}

typedef Progress = void Function(int done, int total);

/// Protocol client on top of a [HaloLink]: request/response matching,
/// file transfer (READ / WRITE_*), OTA and live subscription.
/// Pure Dart; works the same with the BLE and the demo transport.
class HaloSession {
  final HaloLink link;
  final Duration timeout;
  int _req = 0;
  final Map<int, Completer<CmdResponse>> _pending = {};
  StreamSubscription<Uint8List>? _cmdSub;
  Future<void> _tail = Future.value();
  DeviceInfo? info;

  /// Bytes of a READ range per request. Each range is CRC-checked separately
  /// so a bad range can be retried without starting over.
  int readRangeSize = 64 * 1024;

  HaloSession(this.link, {this.timeout = const Duration(seconds: 6)});

  Future<DeviceInfo> open() async {
    if (link.currentState != LinkState.connected) await link.connect();
    _cmdSub ??= link.cmdNotifications.listen(_onCmd);
    final raw = await link.readInfo();
    info = DeviceInfo.parse(utf8.decode(raw));
    return info!;
  }

  Future<void> close() async {
    try {
      await stopLive();
    } catch (_) {}
    _cmdSub?.cancel().ignore();
    _cmdSub = null;
    for (final c in _pending.values) {
      if (!c.isCompleted) c.completeError(StateError('disconnected'));
    }
    _pending.clear();
    await link.disconnect();
  }

  void _onCmd(Uint8List b) {
    CmdResponse r;
    try {
      r = CmdResponse.decode(b);
    } catch (_) {
      return;
    }
    final c = _pending.remove(r.req);
    if (c != null && !c.isCompleted) c.complete(r);
  }

  /// Serialises operations so only one command/transfer is in flight.
  Future<T> _serial<T>(Future<T> Function() f) {
    final c = Completer<T>();
    _tail = _tail.then((_) async {
      try {
        c.complete(await f());
      } catch (e, s) {
        c.completeError(e, s);
      }
    });
    return c.future;
  }

  Future<CmdResponse> _send(Op op, Uint8List payload,
      {Duration? timeout, bool check = true}) async {
    _req = (_req + 1) & 0xFF;
    final req = _req;
    final c = Completer<CmdResponse>();
    _pending[req] = c;
    await link.writeCmd(CmdRequest(op, req, payload).encode());
    final r = await c.future.timeout(timeout ?? this.timeout, onTimeout: () {
      _pending.remove(req);
      throw TimeoutException('${op.name} timed out');
    });
    if (check && !r.ok) throw HaloCmdException(op, r.status);
    return r;
  }

  /// Raw command (serialised).
  Future<CmdResponse> command(Op op, [Uint8List? payload, Duration? timeout]) =>
      _serial(() => _send(op, payload ?? Uint8List(0), timeout: timeout));

  Future<DeviceInfo> queryInfo() async {
    final r = await command(Op.info);
    return info = DeviceInfo.parse(r.text);
  }

  Future<List<FileEntry>> list(String path) async {
    final r = await command(Op.list, Payloads.path(path));
    return FileEntry.parseList(r.text);
  }

  Future<void> delete(String path) => command(Op.delete, Payloads.path(path));

  Future<dynamic> get(String key) async {
    final r = await command(Op.get, Payloads.path(key));
    return r.payload.isEmpty ? null : r.json;
  }

  Future<void> set(String key, Object? value) =>
      command(Op.set, Payloads.set(key, value));

  Future<void> reboot() => command(Op.reboot);
  Future<void> pair(int seconds) => command(Op.pair, Payloads.pair(seconds));
  Future<void> event(int ev, [List<int> arg = const []]) =>
      command(Op.event, Payloads.event(ev, arg));

  // ---------------------------------------------------------------- live

  Stream<List<ChannelValue>> get live => link.liveNotifications.map((b) {
        try {
          return DataPayload.decode(b);
        } catch (_) {
          return const <ChannelValue>[];
        }
      });

  Future<void> startLive(int rateHz, List<int> channels) =>
      command(Op.live, Payloads.live(rateHz, channels));

  Future<void> stopLive() => command(Op.live, Payloads.live(0, const []));

  // ---------------------------------------------------------------- read

  /// Reads a whole file. [size] from LIST; if null, LIST of the parent
  /// directory is used to find it.
  Future<Uint8List> readFile(String path, {int? size, Progress? onProgress}) {
    return _serial(() async {
      var total = size;
      if (total == null) {
        final slash = path.lastIndexOf('/');
        final dir = slash <= 0 ? '/' : path.substring(0, slash);
        final r = await _send(Op.list, Payloads.path(dir));
        final e = FileEntry.parseList(r.text)
            .where((e) => e.name == path.substring(slash + 1));
        if (e.isEmpty) throw HaloCmdException(Op.read, CmdStatus.notFound, path);
        total = e.first.size;
      }
      final out = BytesBuilder(copy: false);
      var off = 0;
      onProgress?.call(0, total);
      while (off < total) {
        final len = (total - off) < readRangeSize ? total - off : readRangeSize;
        Uint8List? chunk;
        Object? lastErr;
        for (var attempt = 0; attempt < 3 && chunk == null; attempt++) {
          try {
            chunk = await _readRange(path, off, len, (d) => onProgress?.call(off + d, total!));
          } on HaloCmdException catch (e) {
            if (e.status != CmdStatus.verifyFailed) rethrow;
            lastErr = e;
          } on TimeoutException catch (e) {
            lastErr = e;
          }
        }
        if (chunk == null) throw lastErr ?? StateError('read failed');
        out.add(chunk);
        off += chunk.length;
        if (chunk.length < len) break; // device clamped at EOF
      }
      onProgress?.call(off, total);
      return out.toBytes();
    });
  }

  Future<Uint8List> _readRange(
      String path, int offset, int length, void Function(int) onBytes) async {
    final buf = Uint8List(length);
    var got = 0;
    var contiguous = true;
    Timer? idle;
    Completer<void>? allIn;
    final resp = Completer<CmdResponse>();
    _req = (_req + 1) & 0xFF;
    final req = _req;
    _pending[req] = resp;

    void armIdle() {
      idle?.cancel();
      idle = Timer(timeout, () {
        _pending.remove(req);
        if (!resp.isCompleted) {
          resp.completeError(TimeoutException('READ $path timed out'));
        }
      });
    }

    final sub = link.bulkNotifications.listen((b) {
      if (b.length <= 4) return; // flow-control style notification, not data
      final c = BulkChunk.decode(b);
      final rel = c.offset - offset;
      if (rel != got) contiguous = false;
      if (rel < 0 || rel + c.data.length > length) return;
      buf.setRange(rel, rel + c.data.length, c.data);
      got = rel + c.data.length;
      onBytes(got);
      armIdle();
      final w = allIn;
      if (got >= length && w != null && !w.isCompleted) w.complete();
    });
    try {
      armIdle();
      await link.writeCmd(
          CmdRequest(Op.read, req, Payloads.read(offset, length, path)).encode());
      final r = await resp.future;
      if (!r.ok) throw HaloCmdException(Op.read, r.status, path);
      // Notifications on different characteristics are not guaranteed to
      // reach us in order, so the response can overtake the last chunks.
      if (got < length) {
        final w = allIn = Completer<void>();
        await w.future.timeout(const Duration(milliseconds: 600), onTimeout: () {});
      }
      final crc = r.payload.length >= 4
          ? ByteData.sublistView(r.payload).getUint32(0, Endian.little)
          : null;
      final data = Uint8List.sublistView(buf, 0, got);
      if (!contiguous || (crc != null && Crc32.of(data) != crc)) {
        throw HaloCmdException(Op.read, CmdStatus.verifyFailed, 'crc32 mismatch');
      }
      return data;
    } finally {
      idle?.cancel();
      sub.cancel().ignore();
    }
  }

  // ---------------------------------------------------------------- write

  /// WRITE_BEGIN + bulk + WRITE_END. The device replaces the file only if
  /// the CRC matches.
  Future<void> writeFile(String path, Uint8List data, {Progress? onProgress}) =>
      _serial(() async {
        await _send(Op.writeBegin, Payloads.writeBegin(data.length, Crc32.of(data), path));
        await _stream(data, onProgress);
        await _send(Op.writeEnd, Uint8List(0), timeout: const Duration(seconds: 15));
      });

  /// OTA_BEGIN + bulk + OTA_END with sha256. Device reboots after success.
  Future<void> ota(Uint8List image, {Progress? onProgress}) => _serial(() async {
        final sha = crypto.sha256.convert(image).bytes;
        await _send(Op.otaBegin, Payloads.otaBegin(image.length, sha),
            timeout: const Duration(seconds: 20)); // device may erase the partition first
        await _stream(image, onProgress);
        await _send(Op.otaEnd, Uint8List(0), timeout: const Duration(seconds: 30));
      });

  /// Streams [data] on `bulk` with the flow control of protocol.md: the
  /// device notifies its received offset every 16 KB, at most 32 KB in flight.
  Future<void> _stream(Uint8List data, Progress? onProgress) async {
    var acked = 0;
    Completer<void>? waiter;
    final sub = link.bulkNotifications.listen((b) {
      if (b.length == 4) {
        final off = ByteData.sublistView(b).getUint32(0, Endian.little);
        if (off > acked) acked = off;
        final w = waiter;
        if (w != null && !w.isCompleted) w.complete();
      }
    });
    try {
      final chunkSize = BulkChunk.chunkSizeForMtu(link.mtu);
      onProgress?.call(0, data.length);
      for (final c in BulkChunk.split(data, link.mtu)) {
        while (c.offset + c.data.length - acked > BulkFlow.maxInFlight) {
          final w = waiter = Completer<void>();
          await w.future.timeout(timeout,
              onTimeout: () => throw TimeoutException('no flow-control ack at $acked'));
        }
        await link.writeBulk(c.encode());
        final done = c.offset + c.data.length;
        if (done % (chunkSize * 8) < chunkSize || done == data.length) {
          onProgress?.call(done, data.length);
        }
      }
      onProgress?.call(data.length, data.length);
    } finally {
      sub.cancel().ignore();
    }
  }
}
