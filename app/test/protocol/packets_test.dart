import 'dart:convert';
import 'dart:typed_data';

import 'package:flutter_test/flutter_test.dart';
import 'package:halo/gen/channels_gen.dart';
import 'package:halo/protocol/crc32.dart';
import 'package:halo/protocol/packets.dart';

void main() {
  group('crc32', () {
    test('standard check value', () {
      expect(Crc32.of(ascii.encode('123456789')), 0xCBF43926);
      expect(Crc32.of(const []), 0);
    });
    test('incremental equals one-shot', () {
      final data = List<int>.generate(10000, (i) => (i * 31) & 0xFF);
      final c = Crc32()
        ..add(data, 0, 1234)
        ..add(data, 1234);
      expect(c.value, Crc32.of(data));
    });
  });

  group('DATA / live payload', () {
    test('exact little-endian layout', () {
      final b = DataPayload.encode(const [ChannelValue(0x0001, 1.0), ChannelValue(0x2001, -2.5)]);
      expect(b, [
        2, // count
        0x01, 0x00, 0x00, 0x00, 0x80, 0x3F, // rpm, 1.0f
        0x01, 0x20, 0x00, 0x00, 0x20, 0xC0, // boost, -2.5f
      ]);
    });
    test('round trip incl. NaN', () {
      final vals = [
        for (final c in Channels.all) ChannelValue(c.id, c.id.toDouble() / 7),
        const ChannelValue(0x000B, double.nan),
      ];
      final back = DataPayload.decode(DataPayload.encode(vals));
      expect(back.length, vals.length);
      for (var i = 0; i < vals.length - 1; i++) {
        expect(back[i].channel, vals[i].channel);
        expect(back[i].value, closeTo(vals[i].value, 1e-3));
      }
      expect(back.last.value.isNaN, isTrue);
    });
    test('truncated packet is rejected', () {
      final b = DataPayload.encode(const [ChannelValue(1, 1), ChannelValue(2, 2)]);
      expect(() => DataPayload.decode(Uint8List.sublistView(b, 0, b.length - 1)), throwsFormatException);
    });
    test('values per notification', () {
      expect(DataPayload.maxValuesForMtu(23), 3);
      expect(DataPayload.maxValuesForMtu(247), 40);
      expect(DataPayload.maxValuesForMtu(517), 85);
    });
  });

  group('ESP-NOW header', () {
    test('round trip and layout', () {
      const h = EspNowHeader(0x01, 0x8F21A0C4, 0x3A41F2, 200);
      final b = h.encode();
      expect(b.length, 12);
      expect(b.sublist(0, 4), [0x48, 0x4C, 2, 1]);
      expect(b.sublist(4, 8), [0xC4, 0xA0, 0x21, 0x8F]);
      final d = EspNowHeader.decode(b);
      expect(d.networkId, 0x8F21A0C4);
      expect(d.deviceId, 0x3A41F2);
      expect(d.seq, 200);
    });
  });

  group('cmd framing', () {
    test('request bytes', () {
      final q = CmdRequest(Op.list, 7, Payloads.path('/logs'));
      expect(q.encode(), [0x02, 7, ...ascii.encode('/logs')]);
      final d = CmdRequest.decode(q.encode());
      expect(d.op, Op.list);
      expect(d.req, 7);
      expect(utf8.decode(d.payload), '/logs');
    });
    test('response bytes', () {
      final r = CmdResponse(Op.get.code, 9, CmdStatus.ok, Uint8List.fromList(utf8.encode('"x"')));
      expect(r.encode().sublist(0, 3), [0x87, 9, 0]);
      final d = CmdResponse.decode(r.encode());
      expect(d.op, Op.get);
      expect(d.ok, isTrue);
      expect(d.json, 'x');
    });
    test('status codes', () {
      for (final s in CmdStatus.values) {
        expect(CmdResponse.decode(CmdResponse(1, 1, s).encode()).status, s);
      }
      expect(() => CmdResponse.decode(Uint8List.fromList([0x01, 1, 0])), throwsFormatException);
    });
    test('op codes match protocol.md', () {
      expect({for (final o in Op.values) o.name: o.code}, {
        'info': 1, 'list': 2, 'read': 3, 'writeBegin': 4, 'writeEnd': 5, 'delete': 6, 'get': 7, 'set': 8,
        'live': 9, 'otaBegin': 10, 'otaEnd': 11, 'reboot': 12, 'relay': 13, 'pair': 14, 'event': 15,
      });
    });
  });

  group('payloads', () {
    test('READ', () {
      final b = Payloads.read(0x10, 0x2000, '/logs/a.csv');
      expect(b.sublist(0, 8), [0x10, 0, 0, 0, 0x00, 0x20, 0, 0]);
      final p = Payloads.parseRead(b);
      expect((p.offset, p.length, p.path), (0x10, 0x2000, '/logs/a.csv'));
    });
    test('WRITE_BEGIN', () {
      final p = Payloads.parseWriteBegin(Payloads.writeBegin(1234, 0xDEADBEEF, '/cfg/screens/x.json'));
      expect((p.size, p.crc32, p.path), (1234, 0xDEADBEEF, '/cfg/screens/x.json'));
    });
    test('SET is key NUL json', () {
      final b = Payloads.set('shift', {'rpm': [5800, 6000]});
      expect(utf8.decode(b), 'shift\u0000{"rpm":[5800,6000]}');
      final p = Payloads.parseSet(b);
      expect(p.key, 'shift');
      expect(p.value, {'rpm': [5800, 6000]});
    });
    test('LIVE', () {
      final b = Payloads.live(20, [0x0001, 0x0002, 0x3001]);
      expect(b, [20, 3, 0x01, 0, 0x02, 0, 0x01, 0x30]);
      expect(Payloads.parseLive(b).channels, [1, 2, 0x3001]);
      expect(Payloads.live(0, const []), [0, 0]); // stop
    });
    test('OTA_BEGIN', () {
      final sha = List<int>.generate(32, (i) => i);
      final b = Payloads.otaBegin(0x00012345, sha);
      expect(b.length, 36);
      final p = Payloads.parseOtaBegin(b);
      expect(p.size, 0x12345);
      expect(p.sha256, sha);
      expect(() => Payloads.otaBegin(1, [1, 2]), throwsArgumentError);
    });
  });

  group('bulk chunking', () {
    test('chunk size = MTU - 3 - 8', () {
      expect(BulkChunk.chunkSizeForMtu(517), 506);
      expect(BulkChunk.chunkSizeForMtu(247), 236);
      expect(BulkChunk.chunkSizeForMtu(23), 12);
    });
    test('split covers data exactly, in order, and fits the MTU', () {
      final data = Uint8List.fromList(List.generate(5000, (i) => i & 0xFF));
      final chunks = BulkChunk.split(data, 247).toList();
      expect(chunks.length, (5000 / 236).ceil());
      var expectOff = 0;
      final out = BytesBuilder();
      for (final c in chunks) {
        expect(c.offset, expectOff);
        final enc = c.encode();
        expect(enc.length, lessThanOrEqualTo(247 - 3));
        final d = BulkChunk.decode(enc);
        expect(d.offset, c.offset);
        out.add(d.data);
        expectOff += c.data.length;
      }
      expect(out.toBytes(), data);
    });
    test('empty data gives no chunks', () {
      expect(BulkChunk.split(Uint8List(0), 247), isEmpty);
    });
  });

  group('advertisement', () {
    test('name + manufacturer data', () {
      final md = HaloAdvert.encodeManufacturerData(2, 0x8F21A0C4);
      expect(md, [0xFF, 0xFF, 2, 0xC4, 0xA0, 0x21, 0x8F]);
      final a = HaloAdvert.parse('Halo-Gauge-3A41F2', md)!;
      expect(a.kindName, 'Gauge');
      expect(a.idHex, '3A41F2');
      expect(a.kind, 2);
      expect(a.networkHex, '8F21A0C4');
    });
    test('non-Halo and missing data', () {
      expect(HaloAdvert.parse('Other', Uint8List(0)), isNull);
      final a = HaloAdvert.parse('Halo-Hub-000001', Uint8List(0))!;
      expect(a.networkId, isNull);
      expect(a.networkHex, '');
    });
  });

  test('INFO and LIST json', () {
    final i = DeviceInfo.parse(
        '{"kind":"gauge","id":"3A41F2","fw":"0.3.0","board":"ws-amoled-175","caps":["gps","sd","imu"],"network":"8F21A0C4","role":"leader","name":"Left pillar"}');
    expect(i.isGauge, isTrue);
    expect(i.isLeader, isTrue);
    expect(i.caps, ['gps', 'sd', 'imu']);
    final l = FileEntry.parseList('[{"n":"log_0003.csv","s":123456,"t":1765000000}]');
    expect(l.single.name, 'log_0003.csv');
    expect(l.single.size, 123456);
    expect(l.single.dateTime.year, 2025);
  });
}
