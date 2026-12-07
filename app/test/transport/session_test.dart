import 'dart:async';
import 'dart:convert';
import 'dart:math';
import 'dart:typed_data';

import 'package:crypto/crypto.dart' as crypto;
import 'package:flutter_test/flutter_test.dart';
import 'package:halo/gen/channels_gen.dart';
import 'package:halo/protocol/log_csv.dart';
import 'package:halo/protocol/packets.dart';
import 'package:halo/transport/demo_device.dart';
import 'package:halo/transport/session.dart';

/// End-to-end: the protocol client against the simulated device, bytes and all.
void main() {
  late DemoDevice dev;
  late DemoLink link;
  late HaloSession s;

  setUp(() async {
    dev = DemoDevice(id: 'AB12CD', initialFiles: {'/cfg/screens/boost.json': '{"v":1}'})..addSampleLogs();
    link = DemoLink(dev, latency: Duration.zero);
    s = HaloSession(link, timeout: const Duration(seconds: 2));
    await s.open();
  });

  tearDown(() => s.close());

  test('INFO', () async {
    expect(s.info!.id, 'AB12CD');
    final i = await s.queryInfo();
    expect(i.kind, 'gauge');
    expect(i.caps, contains('sd'));
  });

  test('LIST', () async {
    final l = await s.list('/logs');
    expect(l.map((e) => e.name), containsAll(['20261201_183012.csv', 'perf.csv']));
    final root = await s.list('/cfg');
    expect(root.single.name, 'screens/');
  });

  test('READ multi-range with crc32', () async {
    s.readRangeSize = 16 * 1024; // force several ranges
    final path = '/logs/20261201_183012.csv';
    final want = dev.files[path]!;
    expect(want.length, greaterThan(100 * 1024));
    final progress = <int>[];
    final got = await s.readFile(path, onProgress: (d, t) => progress.add(d));
    expect(got, want);
    expect(progress.last, want.length);
    final log = HaloLog.parse(utf8.decode(got));
    expect(log.rows, 1500);
    expect(log.hasTrack, isTrue);
  });

  test('READ retries a corrupted range', () async {
    dev.corruptNextRead = true;
    final path = '/logs/perf.csv';
    expect(await s.readFile(path), dev.files[path]);
    expect(dev.corruptNextRead, isFalse);
  });

  test('READ missing file', () async {
    expect(() => s.readFile('/logs/nope.csv', size: 10),
        throwsA(isA<HaloCmdException>().having((e) => e.status, 'status', CmdStatus.notFound)));
  });

  test('WRITE with flow control, then read back', () async {
    final data = Uint8List.fromList(List.generate(100 * 1024 + 7, (i) => (i * 13) & 0xFF));
    await s.writeFile('/cfg/screens/big.json', data);
    expect(dev.files['/cfg/screens/big.json'], data);
    expect(await s.readFile('/cfg/screens/big.json'), data);
  });

  test('WRITE_END rejects a crc mismatch and keeps the old file', () async {
    final old = dev.files['/cfg/screens/boost.json'];
    final req = CmdRequest(Op.writeBegin, 200, Payloads.writeBegin(4, 0x12345678, '/cfg/screens/boost.json'));
    final responses = link.cmdNotifications.map(CmdResponse.decode);
    final first = responses.first;
    await link.writeCmd(req.encode());
    expect((await first).ok, isTrue);
    await link.writeBulk(BulkChunk(0, Uint8List.fromList([1, 2, 3, 4])).encode());
    final end = responses.first;
    await link.writeCmd(CmdRequest(Op.writeEnd, 201).encode());
    expect((await end).status, CmdStatus.verifyFailed);
    expect(dev.files['/cfg/screens/boost.json'], old);
  });

  test('DELETE', () async {
    await s.delete('/logs/perf.csv');
    expect(dev.files.containsKey('/logs/perf.csv'), isFalse);
    expect(() => s.delete('/logs/perf.csv'), throwsA(isA<HaloCmdException>()));
  });

  test('GET / SET', () async {
    expect(await s.get('shift'), {'rpm': [5800, 6000, 6200, 6400]});
    await s.set('name', 'Left pillar');
    expect(await s.get('name'), 'Left pillar');
    expect((await s.queryInfo()).name, 'Left pillar');
    expect(() => s.get('nope'), throwsA(isA<HaloCmdException>()));
  });

  test('OTA with sha256', () async {
    final img = Uint8List.fromList(List.generate(200 * 1024, (i) => Random(1).nextInt(256)));
    await s.ota(img);
    expect((await s.queryInfo()).fw, '0.3.1');
  });

  test('OTA hash mismatch is reported', () async {
    final req = CmdRequest(Op.otaBegin, 50, Payloads.otaBegin(3, crypto.sha256.convert([9, 9, 9]).bytes));
    final responses = link.cmdNotifications.map(CmdResponse.decode);
    var next = responses.first;
    await link.writeCmd(req.encode());
    expect((await next).ok, isTrue);
    await link.writeBulk(BulkChunk(0, Uint8List.fromList([1, 2, 3])).encode());
    next = responses.first;
    await link.writeCmd(CmdRequest(Op.otaEnd, 51).encode());
    expect((await next).status, CmdStatus.verifyFailed);
    expect(dev.fw, '0.3.0');
  });

  test('LIVE subscription delivers requested channels', () async {
    final got = Completer<List<ChannelValue>>();
    final sub = s.live.listen((v) {
      if (!got.isCompleted) got.complete(v);
    });
    await s.startLive(50, [Channels.rpm.id, Channels.map.id, Channels.baro.id]);
    final v = await got.future.timeout(const Duration(seconds: 2));
    expect(v.map((e) => e.channel), [Channels.rpm.id, Channels.map.id, Channels.baro.id]);
    expect(v.first.value, greaterThan(500));
    await s.stopLive();
    await sub.cancel();
  });

  test('unknown op gets status 1', () async {
    final r = link.cmdNotifications.first;
    await link.writeCmd(Uint8List.fromList([0x55, 3]));
    final resp = CmdResponse.decode(await r);
    expect(resp.status, CmdStatus.unknownOp);
    expect(resp.req, 3);
  });
}
