import 'dart:io';

import 'package:flutter_reactive_ble/flutter_reactive_ble.dart';
import 'package:material_ui/material_ui.dart';
import 'package:path_provider/path_provider.dart';
import 'package:provider/provider.dart';

import 'state/app_settings.dart';
import 'state/device_manager.dart';
import 'state/live_data.dart';
import 'state/stores.dart';
import 'transport/ble_link.dart';
import 'transport/demo_device.dart';
import 'ui/garage_screen.dart';
import 'ui/gauges_screen.dart';
import 'ui/layout_painter.dart';
import 'ui/live_screen.dart';
import 'ui/logs_screen.dart';
import 'ui/more_screen.dart';
import 'ui/theme.dart';

/// Everything the UI needs, created once at startup.
class AppServices {
  final AppSettings settings;
  final LayoutStore layouts;
  final LogStore logs;
  final DeviceManager devices;
  final LiveData live;
  final Map<String, DemoDevice> demoDevices;
  AlertLimits alerts;

  AppServices({
    required this.settings,
    required this.layouts,
    required this.logs,
    required this.devices,
    required this.live,
    required this.demoDevices,
    this.alerts = const {},
  }) {
    devices.addListener(_onDevices);
  }

  void _onDevices() {
    final s = devices.session;
    live.attach(s);
    if (s == null) {
      alerts = alertsFrom(demoDevices.values.first.settings['alerts']);
    } else {
      s.get('alerts').then((v) => alerts = alertsFrom(v)).catchError((_) => alerts);
    }
  }

  static AlertLimits alertsFrom(Object? v) {
    final out = <String, ({double? warn, double? crit})>{};
    if (v is List) {
      for (final a in v) {
        if (a is Map && a['ch'] != null) {
          out[a['ch'].toString()] = (
            warn: (a['warn'] as num?)?.toDouble(),
            crit: (a['crit'] as num?)?.toDouble(),
          );
        }
      }
    }
    return out;
  }

  static Map<String, DemoDevice> makeDemoDevices(LayoutStore layouts, {int? bytesPerSecond}) {
    final screens = {
      for (final e in layouts.builtinJson.entries) '/cfg/screens/${e.key}.json': e.value,
    };
    final gauge = DemoDevice(
      id: 'DE0001',
      name: 'Demo gauge',
      initialFiles: screens,
      bytesPerSecond: bytesPerSecond,
    )..addSampleLogs();
    final hub = DemoDevice(id: 'DE0002', kind: 'hub', role: 'hub', name: 'Demo hub', fw: '0.2.4');
    return {gauge.id: gauge, hub.id: hub};
  }

  /// Production wiring: documents dir storage, BLE + demo transports.
  static Future<AppServices> create() async {
    Directory? docs;
    try {
      docs = await getApplicationDocumentsDirectory();
    } catch (_) {}
    final settings = AppSettings(docs == null ? null : File('${docs.path}/app_settings.json'));
    await settings.load();
    final layouts = LayoutStore(docs == null ? null : Directory('${docs.path}/layouts'));
    await layouts.load();
    final logs = LogStore(docs == null ? null : Directory('${docs.path}/logs'));
    await logs.load();
    final demo = makeDemoDevices(layouts, bytesPerSecond: 90 * 1024);
    final hasBle = Platform.isAndroid || Platform.isIOS;
    final devices = DeviceManager(
      demoScanner: DemoScanner(demo),
      bleScanner: hasBle ? BleScanner(FlutterReactiveBle()) : null,
    );
    final live = LiveData()..start();
    final s = AppServices(
        settings: settings, layouts: layouts, logs: logs, devices: devices, live: live, demoDevices: demo);
    s.alerts = alertsFrom(demo.values.first.settings['alerts']);
    return s;
  }
}

class HaloApp extends StatelessWidget {
  final AppServices services;
  final int initialTab;
  final Widget? home; // tests/screenshots
  const HaloApp({super.key, required this.services, this.initialTab = 0, this.home});

  @override
  Widget build(BuildContext context) {
    return MultiProvider(
      providers: [
        Provider.value(value: services),
        ChangeNotifierProvider.value(value: services.settings),
        ChangeNotifierProvider.value(value: services.devices),
        ChangeNotifierProvider.value(value: services.layouts),
        ChangeNotifierProvider.value(value: services.logs),
        // LiveData (services.live) ticks ~30x/s; it is passed to painters
        // explicitly instead of being provided, so whole screens don't rebuild.
      ],
      child: MaterialApp(
        title: 'Halo',
        debugShowCheckedModeBanner: false,
        theme: haloTheme(),
        darkTheme: haloTheme(),
        themeMode: ThemeMode.dark,
        home: home ?? HomeShell(initialTab: initialTab),
      ),
    );
  }
}

class HomeShell extends StatefulWidget {
  final int initialTab;
  const HomeShell({super.key, this.initialTab = 0});

  @override
  State<HomeShell> createState() => HomeShellState();
}

class HomeShellState extends State<HomeShell> {
  late int _tab = widget.initialTab;

  void goTo(int tab) => setState(() => _tab = tab);

  @override
  Widget build(BuildContext context) {
    final pages = const [GarageScreen(), LiveScreen(), GaugesScreen(), LogsScreen(), MoreScreen()];
    return Scaffold(
      body: IndexedStack(index: _tab, children: [
        for (var i = 0; i < pages.length; i++) TickerMode(enabled: i == _tab, child: pages[i]),
      ]),
      bottomNavigationBar: NavigationBar(
        selectedIndex: _tab,
        onDestinationSelected: goTo,
        destinations: const [
          NavigationDestination(icon: Icon(Icons.garage_outlined), selectedIcon: Icon(Icons.garage), label: 'Garage'),
          NavigationDestination(icon: Icon(Icons.speed_outlined), selectedIcon: Icon(Icons.speed), label: 'Live'),
          NavigationDestination(
              icon: Icon(Icons.radio_button_unchecked), selectedIcon: Icon(Icons.radio_button_checked), label: 'Gauges'),
          NavigationDestination(icon: Icon(Icons.timeline_outlined), selectedIcon: Icon(Icons.timeline), label: 'Logs'),
          NavigationDestination(icon: Icon(Icons.more_horiz), label: 'More'),
        ],
      ),
    );
  }
}
