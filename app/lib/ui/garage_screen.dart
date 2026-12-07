import 'dart:convert';

import 'package:material_ui/material_ui.dart';
import 'package:provider/provider.dart';

import '../protocol/packets.dart';
import '../state/device_manager.dart';
import '../transport/link.dart';
import 'theme.dart';

class GarageScreen extends StatelessWidget {
  const GarageScreen({super.key});

  @override
  Widget build(BuildContext context) {
    final dm = context.watch<DeviceManager>();
    final groups = dm.byNetwork;
    return Scaffold(
      appBar: AppBar(
        title: const Text('Garage'),
        actions: [
          if (dm.bleAvailable)
            Padding(
              padding: const EdgeInsets.only(right: 8),
              child: dm.scanning
                  ? TextButton.icon(
                      onPressed: dm.stopScan,
                      icon: const SizedBox(
                          width: 16, height: 16, child: CircularProgressIndicator(strokeWidth: 2)),
                      label: const Text('Scanning'))
                  : TextButton.icon(
                      onPressed: dm.startScan,
                      icon: const Icon(Icons.bluetooth_searching),
                      label: const Text('Scan')),
            ),
        ],
      ),
      body: ListView(
        padding: const EdgeInsets.only(bottom: 24),
        children: [
          if (dm.connected != null && dm.info != null)
            Padding(
              padding: const EdgeInsets.fromLTRB(16, 8, 16, 0),
              child: _ConnectedCard(device: dm.connected!, info: dm.info!),
            )
          else
            const Padding(
              padding: EdgeInsets.fromLTRB(16, 8, 16, 0),
              child: _Hero(),
            ),
          if (dm.scanError != null) _Banner(dm.scanError!, HaloColors.warn),
          if (dm.connectError != null) _Banner('Connect failed: ${dm.connectError}', HaloColors.crit),
          for (final e in groups.entries) ...[
            SectionLabel(e.key.isEmpty ? 'Unpaired' : 'Car network ${e.key}',
                trailing: Text('${e.value.length} device${e.value.length == 1 ? '' : 's'}',
                    style: const TextStyle(color: HaloColors.sub, fontSize: 12))),
            Padding(
              padding: const EdgeInsets.symmetric(horizontal: 16),
              child: Card(
                child: Column(children: [
                  for (var i = 0; i < e.value.length; i++) ...[
                    if (i > 0) const Divider(indent: 72),
                    _DeviceTile(e.value[i]),
                  ],
                ]),
              ),
            ),
          ],
          if (!dm.bleAvailable)
            const Padding(
              padding: EdgeInsets.all(24),
              child: Text('Bluetooth is not available on this platform. Demo devices only.',
                  textAlign: TextAlign.center, style: TextStyle(color: HaloColors.sub)),
            ),
        ],
      ),
    );
  }
}

class _Banner extends StatelessWidget {
  final String text;
  final Color color;
  const _Banner(this.text, this.color);
  @override
  Widget build(BuildContext context) => Padding(
        padding: const EdgeInsets.fromLTRB(16, 12, 16, 0),
        child: Container(
          padding: const EdgeInsets.all(12),
          decoration: BoxDecoration(
            color: color.withValues(alpha: 0.12),
            borderRadius: BorderRadius.circular(12),
            border: Border.all(color: color.withValues(alpha: 0.4)),
          ),
          child: Text(text, style: TextStyle(color: color)),
        ),
      );
}

class _Hero extends StatelessWidget {
  const _Hero();
  @override
  Widget build(BuildContext context) => Container(
        padding: const EdgeInsets.all(20),
        decoration: BoxDecoration(
          borderRadius: BorderRadius.circular(22),
          gradient: const LinearGradient(
            begin: Alignment.topLeft,
            end: Alignment.bottomRight,
            colors: [Color(0xFF06243A), Color(0xFF050608)],
          ),
          border: Border.all(color: HaloColors.outline),
        ),
        child: const Row(children: [
          _HaloRing(size: 56),
          SizedBox(width: 16),
          Expanded(
            child: Column(crossAxisAlignment: CrossAxisAlignment.start, children: [
              Text('No gauge connected',
                  style: TextStyle(fontSize: 18, fontWeight: FontWeight.w600)),
              SizedBox(height: 4),
              Text('Scan for Halo devices nearby, or try the demo gauge below.',
                  style: TextStyle(color: HaloColors.sub, height: 1.3)),
            ]),
          ),
        ]),
      );
}

class _HaloRing extends StatelessWidget {
  final double size;
  final bool active;
  const _HaloRing({required this.size, this.active = false});
  @override
  Widget build(BuildContext context) => Container(
        width: size,
        height: size,
        decoration: BoxDecoration(
          shape: BoxShape.circle,
          color: Colors.black,
          border: Border.all(color: HaloColors.accent, width: size / 14),
          boxShadow: active
              ? [BoxShadow(color: HaloColors.accent.withValues(alpha: 0.45), blurRadius: 18)]
              : null,
        ),
      );
}

class _ConnectedCard extends StatelessWidget {
  final DiscoveredHalo device;
  final DeviceInfo info;
  const _ConnectedCard({required this.device, required this.info});

  @override
  Widget build(BuildContext context) {
    final dm = context.read<DeviceManager>();
    return Container(
      padding: const EdgeInsets.all(20),
      decoration: BoxDecoration(
        borderRadius: BorderRadius.circular(22),
        gradient: const LinearGradient(
          begin: Alignment.topLeft,
          end: Alignment.bottomRight,
          colors: [Color(0xFF053252), Color(0xFF050608)],
        ),
        border: Border.all(color: HaloColors.accent.withValues(alpha: 0.35)),
      ),
      child: Column(crossAxisAlignment: CrossAxisAlignment.start, children: [
        Row(children: [
          const _HaloRing(size: 52, active: true),
          const SizedBox(width: 16),
          Expanded(
            child: Column(crossAxisAlignment: CrossAxisAlignment.start, children: [
              Row(children: [
                Container(
                  width: 8,
                  height: 8,
                  decoration: const BoxDecoration(color: HaloColors.ok, shape: BoxShape.circle),
                ),
                const SizedBox(width: 6),
                Text(device.demo ? 'CONNECTED · DEMO' : 'CONNECTED',
                    style: const TextStyle(
                        fontSize: 11, letterSpacing: 1.3, color: HaloColors.ok, fontWeight: FontWeight.w600)),
              ]),
              const SizedBox(height: 4),
              Text(info.name.isEmpty ? device.name : info.name,
                  style: const TextStyle(fontSize: 22, fontWeight: FontWeight.w600)),
              Text('${_cap(info.kind)} · ${info.id} · fw ${info.fw}',
                  style: const TextStyle(color: HaloColors.sub)),
            ]),
          ),
        ]),
        const SizedBox(height: 16),
        Wrap(spacing: 8, runSpacing: 8, children: [
          _Pill(Icons.workspace_premium_outlined, _cap(info.role)),
          for (final c in info.caps) _Pill(_capIcon(c), c.toUpperCase()),
          _Pill(Icons.memory, info.board),
          _Pill(Icons.hub_outlined, info.network),
        ]),
        const SizedBox(height: 12),
        Theme(
          data: Theme.of(context).copyWith(dividerColor: Colors.transparent),
          child: ExpansionTile(
            tilePadding: EdgeInsets.zero,
            title: const Text('INFO', style: TextStyle(fontSize: 13, color: HaloColors.sub, letterSpacing: 1.2)),
            children: [
              Container(
                width: double.infinity,
                padding: const EdgeInsets.all(12),
                decoration: BoxDecoration(color: Colors.black54, borderRadius: BorderRadius.circular(10)),
                child: Text(const JsonEncoder.withIndent('  ').convert(info.raw),
                    style: const TextStyle(fontFamily: 'monospace', fontSize: 12, color: HaloColors.sub)),
              ),
            ],
          ),
        ),
        Row(children: [
          OutlinedButton.icon(
            onPressed: dm.disconnect,
            icon: const Icon(Icons.link_off, size: 18),
            label: const Text('Disconnect'),
          ),
          const Spacer(),
          if (info.isHub)
            TextButton.icon(
              onPressed: () async {
                await dm.session?.pair(60);
                if (context.mounted) {
                  ScaffoldMessenger.of(context)
                      .showSnackBar(const SnackBar(content: Text('Pairing open for 60 s')));
                }
              },
              icon: const Icon(Icons.add_link),
              label: const Text('Pair gauge'),
            ),
        ]),
      ]),
    );
  }

  static IconData _capIcon(String c) => switch (c) {
        'gps' => Icons.satellite_alt_outlined,
        'sd' => Icons.sd_card_outlined,
        'imu' => Icons.threesixty,
        'can' => Icons.cable,
        _ => Icons.check_circle_outline,
      };
}

String _cap(String s) => s.isEmpty ? s : s[0].toUpperCase() + s.substring(1);

class _Pill extends StatelessWidget {
  final IconData icon;
  final String text;
  const _Pill(this.icon, this.text);
  @override
  Widget build(BuildContext context) => Container(
        padding: const EdgeInsets.symmetric(horizontal: 10, vertical: 6),
        decoration: BoxDecoration(
          color: Colors.white.withValues(alpha: 0.06),
          borderRadius: BorderRadius.circular(20),
          border: Border.all(color: Colors.white.withValues(alpha: 0.08)),
        ),
        child: Row(mainAxisSize: MainAxisSize.min, children: [
          Icon(icon, size: 14, color: HaloColors.accent),
          const SizedBox(width: 6),
          Text(text, style: const TextStyle(fontSize: 12)),
        ]),
      );
}

class _DeviceTile extends StatelessWidget {
  final DiscoveredHalo d;
  const _DeviceTile(this.d);

  @override
  Widget build(BuildContext context) {
    final dm = context.watch<DeviceManager>();
    final isConnected = dm.connected?.id == d.id;
    final connecting = dm.connectingId == d.id;
    final isGauge = d.advert.kind == 2 || d.advert.kindName.toLowerCase() == 'gauge';
    return ListTile(
      contentPadding: const EdgeInsets.symmetric(horizontal: 16, vertical: 4),
      leading: Container(
        width: 42,
        height: 42,
        decoration: BoxDecoration(
          shape: isGauge ? BoxShape.circle : BoxShape.rectangle,
          borderRadius: isGauge ? null : BorderRadius.circular(10),
          color: HaloColors.surface2,
          border: Border.all(color: isConnected ? HaloColors.accent : HaloColors.outline, width: 2),
        ),
        child: Icon(isGauge ? Icons.speed : Icons.settings_input_component,
            size: 20, color: isConnected ? HaloColors.accent : HaloColors.sub),
      ),
      title: Row(children: [
        Flexible(child: Text(d.name, overflow: TextOverflow.ellipsis)),
        if (d.demo) ...[
          const SizedBox(width: 8),
          Container(
            padding: const EdgeInsets.symmetric(horizontal: 6, vertical: 2),
            decoration: BoxDecoration(
                color: HaloColors.warn.withValues(alpha: 0.15), borderRadius: BorderRadius.circular(6)),
            child: const Text('DEMO',
                style: TextStyle(fontSize: 10, color: HaloColors.warn, fontWeight: FontWeight.w700)),
          ),
        ],
      ]),
      subtitle: Text(
        '${isGauge ? 'Gauge' : 'Hub'} · ${d.advert.idHex}${d.demo ? '' : ' · ${d.rssi} dBm'}',
        style: const TextStyle(color: HaloColors.sub),
      ),
      trailing: connecting
          ? const SizedBox(width: 22, height: 22, child: CircularProgressIndicator(strokeWidth: 2))
          : isConnected
              ? const Icon(Icons.check_circle, color: HaloColors.accent)
              : FilledButton.tonal(
                  onPressed: () => dm.connect(d),
                  style: FilledButton.styleFrom(
                    backgroundColor: HaloColors.accent.withValues(alpha: 0.15),
                    foregroundColor: HaloColors.accent,
                    shape: const StadiumBorder(),
                  ),
                  child: const Text('Connect'),
                ),
    );
  }
}
