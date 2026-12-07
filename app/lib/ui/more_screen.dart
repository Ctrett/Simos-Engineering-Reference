import 'package:material_ui/material_ui.dart';
import 'package:provider/provider.dart';

import '../state/device_manager.dart';
import 'device_settings_screen.dart';
import 'firmware_screen.dart';
import 'live_screen.dart';
import 'theme.dart';

class MoreScreen extends StatelessWidget {
  const MoreScreen({super.key});

  @override
  Widget build(BuildContext context) {
    final dm = context.watch<DeviceManager>();
    final name = dm.info?.name;
    void push(Widget w) => Navigator.of(context).push(MaterialPageRoute<void>(builder: (_) => w));
    return Scaffold(
      appBar: AppBar(title: const Text('More')),
      body: ListView(children: [
        const SectionLabel('Device'),
        _card([
          ListTile(
            leading: const Icon(Icons.tune),
            title: const Text('Device settings'),
            subtitle: Text(name == null ? 'Connect a device first' : 'Name, units, brightness, alerts, shift light'),
            trailing: const Icon(Icons.chevron_right),
            enabled: dm.session != null,
            onTap: () => push(const DeviceSettingsScreen()),
          ),
          const Divider(indent: 56),
          ListTile(
            leading: const Icon(Icons.system_update_alt),
            title: const Text('Firmware update'),
            subtitle: Text(dm.info == null ? 'Connect a device first' : 'Installed: ${dm.info!.fw}'),
            trailing: const Icon(Icons.chevron_right),
            enabled: dm.session != null,
            onTap: () => push(const FirmwareScreen()),
          ),
        ]),
        const SectionLabel('App'),
        _card([
          ListTile(
            leading: const Icon(Icons.straighten),
            title: const Text('Display units'),
            subtitle: const Text('Used by Live, the gauge editor and logs'),
            onTap: () => showUnitsSheet(context),
          ),
          const Divider(indent: 56),
          ListTile(
            leading: const Icon(Icons.info_outline),
            title: const Text('About Halo'),
            onTap: () => showAboutDialog(
              context: context,
              applicationName: 'Halo',
              applicationVersion: '0.1.0',
              applicationLegalese:
                  'Gauge ecosystem companion app.\nMap data © OpenStreetMap contributors (ODbL).\n'
                  'Roboto font: Apache License 2.0.',
            ),
          ),
          const Divider(indent: 56),
          ListTile(
            leading: const Icon(Icons.gavel_outlined),
            title: const Text('Open-source licences'),
            onTap: () => showLicensePage(context: context, applicationName: 'Halo'),
          ),
        ]),
        const Padding(
          padding: EdgeInsets.all(24),
          child: Text(
            'Halo is a working name. Not affiliated with Volkswagen AG or Audi AG.',
            textAlign: TextAlign.center,
            style: TextStyle(color: HaloColors.sub, fontSize: 12),
          ),
        ),
      ]),
    );
  }

  Widget _card(List<Widget> c) => Padding(
        padding: const EdgeInsets.symmetric(horizontal: 16),
        child: Card(child: Column(children: c)),
      );
}
