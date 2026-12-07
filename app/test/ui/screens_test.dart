import 'dart:convert';
import 'dart:io';
import 'dart:ui' as ui;

import 'package:flutter/rendering.dart';
import 'package:flutter_test/flutter_test.dart';
import 'package:halo/app.dart';
import 'package:halo/protocol/layout.dart';
import 'package:halo/protocol/log_csv.dart';
import 'package:halo/ui/layout_editor.dart';
import 'package:halo/ui/layout_painter.dart';
import 'package:halo/ui/log_viewer.dart';
import 'package:material_ui/material_ui.dart';

import 'harness.dart';

/// Widget smoke tests for every screen, using demo data. With
/// `HALO_SCREENSHOTS=<dir>` set they also write PNG screenshots there:
///
///   HALO_SCREENSHOTS=/tmp/screens flutter test test/ui/screens_test.dart
final String? outDir = Platform.environment['HALO_SCREENSHOTS'];

const phone = Size(390, 844); // logical px; rendered at 3x
const dpr = 3.0;

void main() {
  setUpAll(loadFonts);

  Future<void> setPhone(WidgetTester tester) async {
    tester.view.physicalSize = phone * dpr;
    tester.view.devicePixelRatio = dpr;
    addTearDown(tester.view.reset);
  }

  Future<void> snap(WidgetTester tester, GlobalKey key, String name, {double ratio = dpr}) async {
    if (outDir == null) return;
    await tester.runAsync(() async {
      final b = key.currentContext!.findRenderObject()! as RenderRepaintBoundary;
      final img = await b.toImage(pixelRatio: ratio);
      final png = await img.toByteData(format: ui.ImageByteFormat.png);
      Directory(outDir!).createSync(recursive: true);
      File('$outDir/$name.png').writeAsBytesSync(png!.buffer.asUint8List());
    });
  }

  Future<AppServices> services(WidgetTester tester) async =>
      (await tester.runAsync(() => testServices()))!;

  /// Pumps fake time until [f] completes (device ops run on fake timers).
  Future<T> pumpUntil<T>(WidgetTester tester, Future<T> f) async {
    var done = false;
    late T result;
    Object? err;
    f.then((v) {
      result = v;
      done = true;
    }, onError: (Object e) {
      err = e;
      done = true;
    });
    for (var i = 0; i < 500 && !done; i++) {
      await tester.pump(const Duration(milliseconds: 20));
    }
    if (err != null) throw err!;
    if (!done) throw StateError('device operation did not complete');
    return result;
  }

  Future<void> connectDemo(WidgetTester tester, AppServices s) async {
    final d = s.devices.devices.firstWhere((d) => d.demo && d.advert.idHex == 'DE0001');
    await pumpUntil(tester, s.devices.connect(d));
    await tester.pump(const Duration(milliseconds: 200));
    s.live.freezeAt(6.2);
  }

  Future<void> disconnect(WidgetTester tester, AppServices s) async {
    await pumpUntil(tester, s.devices.disconnect());
    await tester.pump(const Duration(seconds: 1));
  }

  testWidgets('garage (connected to demo gauge)', (tester) async {
    await setPhone(tester);
    final s = await services(tester);
    final key = GlobalKey();
    await tester.pumpWidget(RepaintBoundary(key: key, child: HaloApp(services: s)));
    await tester.pump();
    expect(find.text('Garage'), findsWidgets);
    expect(find.textContaining('Halo-Gauge-DE0001'), findsOneWidget);
    await connectDemo(tester, s);
    await tester.pump(const Duration(milliseconds: 100));
    expect(find.text('Demo gauge'), findsWidgets);
    expect(find.textContaining('CONNECTED'), findsOneWidget);
    await snap(tester, key, '1_garage');
    await disconnect(tester, s);
  });

  testWidgets('live tiles', (tester) async {
    await setPhone(tester);
    final s = await services(tester);
    final key = GlobalKey();
    await tester.pumpWidget(RepaintBoundary(key: key, child: HaloApp(services: s, initialTab: 1)));
    await tester.pump(const Duration(milliseconds: 300));
    expect(find.text('BOOST'), findsOneWidget);
    expect(find.text('psi'), findsWidgets);
    await snap(tester, key, '2_live');
    await tester.pump(const Duration(seconds: 1));
  });

  testWidgets('gauges library with device pages', (tester) async {
    await setPhone(tester);
    final s = await services(tester);
    final key = GlobalKey();
    await tester.pumpWidget(RepaintBoundary(key: key, child: HaloApp(services: s, initialTab: 2)));
    await connectDemo(tester, s);
    for (var i = 0; i < 10; i++) {
      await tester.pump(const Duration(milliseconds: 30));
    }
    expect(find.textContaining('PAGES ON'), findsOneWidget);
    expect(find.text('Boost'), findsWidgets);
    await snap(tester, key, '3_gauges');
    await disconnect(tester, s);
  });

  testWidgets('layout editor', (tester) async {
    await setPhone(tester);
    final s = await services(tester);
    final key = GlobalKey();
    final l = s.layouts.byStem('boost')!;
    await tester.pumpWidget(RepaintBoundary(
        key: key, child: HaloApp(services: s, home: LayoutEditorScreen(layout: l, initialSelection: 2))));
    await tester.pump(const Duration(milliseconds: 300));
    expect(find.text('VALUE'), findsOneWidget);
    await snap(tester, key, '4_editor');

    // Add a widget, drag it, delete it.
    await tester.tap(find.byTooltip('Add widget'));
    await tester.pumpAndSettle();
    await tester.tap(find.text('bar').last);
    await tester.pumpAndSettle();
    expect(l.widgets.length, 7);
    expect(l.widgets.last.type, 'bar');
    await tester.tap(find.byTooltip('Delete widget'));
    await tester.pump();
    expect(l.widgets.length, 6);
    await tester.pump(const Duration(seconds: 1));
  });

  testWidgets('log viewer', (tester) async {
    await setPhone(tester);
    final s = await services(tester);
    final csv = s.demoDevices['DE0001']!.files['/logs/20261201_183012.csv']!;
    final log = HaloLog.parse(utf8.decode(csv));
    final key = GlobalKey();
    await tester.pumpWidget(RepaintBoundary(
      key: key,
      child: HaloApp(
        services: s,
        home: LogViewerScreen(
            parsed: log, title: '2026-12-01  18:30:12', showTiles: false, initialCursor: 37.5),
      ),
    ));
    await tester.pump(const Duration(milliseconds: 500));
    expect(find.text('Boost'), findsWidgets);
    await snap(tester, key, '5_log_viewer');
    await tester.pump(const Duration(seconds: 1));
  });

  testWidgets('more, settings and firmware screens', (tester) async {
    await setPhone(tester);
    final s = await services(tester);
    final key = GlobalKey();
    await tester.pumpWidget(RepaintBoundary(key: key, child: HaloApp(services: s, initialTab: 4)));
    await connectDemo(tester, s);
    await tester.tap(find.text('Device settings'));
    for (var i = 0; i < 30; i++) {
      await tester.pump(const Duration(milliseconds: 30));
    }
    expect(find.text('Auto-dim at night'), findsOneWidget);
    await snap(tester, key, '6_settings');
    await tester.pageBack();
    await tester.pumpAndSettle();
    await tester.tap(find.text('Firmware update'));
    await tester.pumpAndSettle();
    expect(find.text('Install update'), findsOneWidget);
    await tester.tap(find.text('Demo image'));
    await tester.pump();
    await snap(tester, key, '7_firmware');
    await tester.pageBack();
    await tester.pumpAndSettle();
    await disconnect(tester, s);
  });

  testWidgets('every built-in layout paints at gauge resolution', (tester) async {
    final s = await services(tester);
    for (final l in s.layouts.builtins) {
      final key = GlobalKey();
      await tester.pumpWidget(Directionality(
        textDirection: TextDirection.ltr,
        child: Center(
          child: RepaintBoundary(
            key: key,
            child: SizedBox(
              width: Layout.canvas,
              height: Layout.canvas,
              child: CustomPaint(
                painter: LayoutPainter(
                    layout: l, live: s.live, units: s.settings.units, alerts: s.alerts, showBezel: false),
              ),
            ),
          ),
        ),
      ));
      expect(tester.takeException(), isNull);
      await snap(tester, key, 'gauge_${l.fileStem}', ratio: 1);
    }
  });
}
