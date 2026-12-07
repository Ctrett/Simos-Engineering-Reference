import 'dart:convert';
import 'dart:io';

import 'package:flutter_test/flutter_test.dart';
import 'package:halo/gen/channels_gen.dart';
import 'package:halo/protocol/alerts.dart';
import 'package:halo/protocol/derived.dart';
import 'package:halo/protocol/layout.dart';
import 'package:halo/protocol/log_csv.dart';
import 'package:halo/protocol/units.dart';

void main() {
  group('derived channels', () {
    test('formulas from channels.yaml', () {
      final v = <int, double>{
        Channels.map.id: 250,
        Channels.baro.id: 100,
        Channels.mapTarget.id: 260,
        Channels.lambda.id: 0.8,
        Channels.knock1.id: 0,
        Channels.knock2.id: -1.5,
        Channels.knock3.id: -3,
        Channels.knock4.id: 0,
      };
      Derived.compute(v);
      expect(v[Channels.boost.id], 150);
      expect(v[Channels.boostTarget.id], 160);
      expect(v[Channels.knockMax.id], -3);
      expect(v[Channels.afr.id], closeTo(11.76, 1e-9));
    });
    test('missing input gives NaN', () {
      final v = <int, double>{Channels.map.id: 250};
      Derived.compute(v);
      expect(v[Channels.boost.id]!.isNaN, isTrue);
    });
    test('sources for subscription', () {
      expect(Derived.sourcesFor([Channels.boost.id, Channels.rpm.id]),
          {Channels.map.id, Channels.baro.id, Channels.rpm.id});
      expect(Derived.sourcesFor([Channels.knockMax.id]).length, 4);
    });
    test('expression parser', () {
      final f = Formula.parse('(a + 2) * -b / max(c, 4)');
      expect(f.inputs, {'a', 'b', 'c'});
      final m = {'a': 1.0, 'b': 2.0, 'c': 3.0};
      expect(f.eval((k) => m[k]), closeTo(-1.5, 1e-12));
      expect(() => Formula.parse('a +'), throwsFormatException);
    });
  });

  group('alert limits', () {
    test('high limit', () {
      const a = AlertLimit(warn: 120, crit: 130);
      expect(a.below, isFalse);
      expect([a.level(100), a.level(125), a.level(131)], [0, 1, 2]);
    });
    test('low limit inferred from crit < warn', () {
      final a = AlertLimit.fromJson({'ch': 'batt', 'warn': 12.0, 'crit': 11.5});
      expect(a.below, isTrue);
      expect([a.level(14), a.level(11.9), a.level(11)], [0, 1, 2]);
    });
    test('explicit below with a single limit', () {
      final a = AlertLimit.fromJson({'ch': 'batt', 'warn': 12, 'below': true});
      expect([a.level(13), a.level(11)], [0, 1]);
    });
  });

  group('units', () {
    const imp = DisplayUnits();
    test('conversions', () {
      expect(imp.toDisplay(Unit.kpa, 100), closeTo(14.50, 0.01));
      expect(DisplayUnits.metric.toDisplay(Unit.kpa, 150), 1.5);
      expect(imp.toDisplay(Unit.c, 100), 212);
      expect(imp.toDisplay(Unit.kmh, 100), closeTo(62.14, 0.01));
      expect(imp.toDisplay(Unit.rpm, 6000), 6000);
      expect(imp.label(Unit.kpa), 'psi');
      expect(DisplayUnits.metric.label(Unit.c), '°C');
    });
    test('round trip', () {
      for (final u in [imp, DisplayUnits.metric, const DisplayUnits(pressure: PressureUnit.kpa)]) {
        for (final unit in [Unit.kpa, Unit.c, Unit.kmh, Unit.lambda]) {
          expect(u.toBase(unit, u.toDisplay(unit, 123.4)), closeTo(123.4, 1e-9));
        }
      }
    });
    test('json', () {
      expect(DisplayUnits.metric.toJson(), {'pressure': 'bar', 'temp': 'c', 'speed': 'kmh'});
      expect(DisplayUnits.fromJson(DisplayUnits.metric.toJson()), DisplayUnits.metric);
    });
  });

  group('halo-log csv', () {
    const sample = '# halo-log v1 car=simos18 device=3A41F2 fw=0.3.0\n'
        'time_s,utc,lat,lon,gps_kmh,rpm[rpm],boost[kpa],oil_temp[c],mark\n'
        '0.000,2026-12-01T18:30:12.000Z,50.1,6.9,0.0,850,-60.5,90,\n'
        '0.050,2026-12-01T18:30:12.050Z,,,,900,,91,\n'
        '0.100,2026-12-01T18:30:12.100Z,50.2,6.95,12.5,1200,10.25,92,mark\n';

    test('parse', () {
      final l = HaloLog.parse(sample);
      expect(l.version, 1);
      expect(l.meta, {'car': 'simos18', 'device': '3A41F2', 'fw': '0.3.0'});
      expect(l.rows, 3);
      expect(l.duration, closeTo(0.1, 1e-9));
      expect(l.columns['boost']!.unitTag, 'kpa');
      expect(l.columns['boost']!.channel, Channels.boost);
      expect(l.columns['boost']!.values[1].isNaN, isTrue);
      expect(l.columns['rpm']!.values[2], 1200);
      expect(l.lat!.values[1].isNaN, isTrue);
      expect(l.hasTrack, isTrue);
      expect(l.marks, [2]);
      expect(l.utc[2], '2026-12-01T18:30:12.100Z');
      expect(l.channelColumns.map((c) => c.key), ['rpm', 'boost', 'oil_temp']);
      expect(l.indexAt(0.06), 1);
      expect(l.indexAt(5), 2);
      expect(l.columns['boost']!.range, (-60.5, 10.25));
    });

    test('writer round trip', () {
      final ch = [Channels.rpm, Channels.boost, Channels.lambda];
      final w = HaloLogWriter(channels: ch, device: 'ABCDEF', fw: '1.2.3');
      for (var i = 0; i < 100; i++) {
        w.row(
          t: i * 0.05,
          utc: 'u$i',
          lat: 50 + i * 1e-5,
          lon: 7,
          gpsKmh: i.toDouble(),
          values: {'rpm': 1000.0 + i, 'boost': i == 50 ? double.nan : i - 20.0, 'lambda': 0.9},
          mark: i == 10 ? 'mark' : '',
        );
      }
      final l = HaloLog.parse(w.toString());
      expect(l.headers, ['time_s', 'utc', 'lat', 'lon', 'gps_kmh', 'rpm[rpm]', 'boost[kpa]', 'lambda[lambda]', 'mark']);
      expect(l.rows, 100);
      expect(l.meta['device'], 'ABCDEF');
      expect(l.columns['rpm']!.values[99], 1099);
      expect(l.columns['boost']!.values[50].isNaN, isTrue);
      expect(l.columns['lambda']!.values[3], closeTo(0.9, 1e-9));
      expect(l.marks, [10]);
      expect(l.time[99], closeTo(4.95, 1e-9));
    });

    test('tolerates CRLF and no comment line', () {
      final l = HaloLog.parse('time_s,rpm[rpm]\r\n0,1\r\n1,2\r\n');
      expect(l.version, 0);
      expect(l.rows, 2);
      expect(l.columns['rpm']!.values[1], 2);
    });
  });

  group('layout json', () {
    final specDir = Directory('../spec/layouts');
    final files = specDir.listSync().whereType<File>().where((f) => f.path.endsWith('.json')).toList();

    test('spec layouts present', () => expect(files.length, greaterThanOrEqualTo(9)));

    for (final f in files) {
      final name = f.uri.pathSegments.last;
      test('round trip $name', () {
        final src = f.readAsStringSync();
        final l = Layout.parse(src);
        expect(jsonDecode(l.encode()), jsonDecode(src));
        expect(l.validate(), isEmpty);
        for (final k in l.channelKeys) {
          expect(Channels.byKey.containsKey(k), isTrue, reason: '$name uses unknown channel $k');
        }
      });
      test('bundled asset in sync: $name', () {
        final asset = File('assets/layouts/$name');
        expect(asset.existsSync(), isTrue, reason: 'run tool/sync_assets.sh');
        expect(asset.readAsStringSync(), f.readAsStringSync(), reason: 'run tool/sync_assets.sh');
      });
    }

    test('unknown fields and widget types survive edits', () {
      const src = '{"v":1,"name":"X","bg":"#000000","future":{"a":1},'
          '"widgets":[{"type":"hologram","ch":"rpm","glow":3},{"type":"value","ch":"rpm","x":1,"y":2,"blink":true}]}';
      final l = Layout.parse(src);
      expect(l.widgets.first.known, isFalse);
      l.widgets[1].x = 100;
      l.widgets[1].min = 0.5;
      final j = jsonDecode(l.encode()) as Map<String, dynamic>;
      expect(j['future'], {'a': 1});
      expect(j['widgets'][0], {'type': 'hologram', 'ch': 'rpm', 'glow': 3});
      expect(j['widgets'][1], {'type': 'value', 'ch': 'rpm', 'x': 100, 'y': 2, 'blink': true, 'min': 0.5});
    });

    test('limits', () {
      final l = Layout(name: 'Big', widgets: [for (var i = 0; i < 33; i++) LayoutWidget.create('label')]);
      expect(l.validate(), contains(startsWith('More than 32')));
      final a = Layout(name: 'A', widgets: [LayoutWidget.create('app'), LayoutWidget.create('label')]);
      expect(a.validate(), contains(startsWith('An app widget')));
    });

    test('device path', () {
      expect(Layout(name: 'My Boost #2').devicePath, '/cfg/screens/my_boost_2.json');
    });

    test('every widget type has sane defaults', () {
      for (final t in widgetTypes) {
        final w = LayoutWidget.create(t);
        expect(w.type, t);
        final l = Layout(name: t, widgets: [w]);
        expect(Layout.parse(l.encode()).widgets.single.toJson(), w.toJson());
      }
    });
  });
}
