import 'dart:io';

import 'package:flutter/services.dart';
import 'package:flutter_test/flutter_test.dart';
import 'package:halo/app.dart';
import 'package:halo/state/app_settings.dart';
import 'package:halo/state/device_manager.dart';
import 'package:halo/state/live_data.dart';
import 'package:halo/state/stores.dart';
import 'package:halo/transport/demo_device.dart';

/// Loads the bundled Roboto fonts and the Material icon font so text in
/// rendered screenshots is real text (flutter_test defaults to box glyphs).
Future<void> loadFonts() async {
  Future<ByteData> file(String p) async => ByteData.sublistView(Uint8List.fromList(await File(p).readAsBytes()));
  final roboto = FontLoader('Roboto')
    ..addFont(file('assets/fonts/Roboto-Regular.ttf'))
    ..addFont(file('assets/fonts/Roboto-Medium.ttf'))
    ..addFont(file('assets/fonts/Roboto-Bold.ttf'));
  await roboto.load();
  final cond = FontLoader('RobotoCondensed')
    ..addFont(file('assets/fonts/RobotoCondensed-Regular.ttf'))
    ..addFont(file('assets/fonts/RobotoCondensed-Bold.ttf'));
  await cond.load();
  // Material icons: from the test asset bundle, else from the Flutter SDK cache.
  ByteData? icons;
  try {
    icons = await rootBundle.load('fonts/MaterialIcons-Regular.otf');
  } catch (_) {
    final flutterRoot = Platform.environment['FLUTTER_ROOT'];
    final p = '$flutterRoot/bin/cache/artifacts/material_fonts/MaterialIcons-Regular.otf';
    if (flutterRoot != null && File(p).existsSync()) icons = await file(p);
  }
  if (icons != null) {
    await (FontLoader('MaterialIcons')..addFont(Future.value(icons))).load();
  }
}

/// App services wired to demo devices only, with a frozen simulator clock.
Future<AppServices> testServices({double t = 6.2, Directory? logsDir}) async {
  final layouts = LayoutStore(null);
  await layouts.load();
  final demo = AppServices.makeDemoDevices(layouts);
  final live = LiveData()..freezeAt(t);
  return AppServices(
    settings: AppSettings(),
    layouts: layouts,
    logs: LogStore(logsDir),
    devices: DeviceManager(demoScanner: DemoScanner(demo)),
    live: live,
    demoDevices: demo,
    alerts: AppServices.alertsFrom(demo.values.first.settings['alerts']),
  );
}
