import 'dart:convert';
import 'dart:typed_data';

import 'package:material_ui/material_ui.dart';
import 'package:provider/provider.dart';

import '../app.dart';
import '../protocol/layout.dart';
import '../protocol/units.dart';
import '../state/app_settings.dart';
import '../state/device_manager.dart';
import '../state/live_data.dart';
import '../state/stores.dart';
import '../transport/session.dart';
import 'layout_editor.dart';
import 'layout_painter.dart';
import 'theme.dart';

class GaugesScreen extends StatefulWidget {
  const GaugesScreen({super.key});
  @override
  State<GaugesScreen> createState() => _GaugesScreenState();
}

class _GaugesScreenState extends State<GaugesScreen> {
  List<String>? _screens; // device page order
  String? _loadedFor;
  bool _dirty = false;
  String? _err;

  Future<void> _loadScreens(HaloSession s, String id) async {
    _loadedFor = id;
    try {
      final v = await s.get('screens');
      setState(() {
        _screens = (v as List?)?.map((e) => e.toString()).toList() ?? [];
        _dirty = false;
        _err = null;
      });
    } catch (e) {
      setState(() => _err = e.toString());
    }
  }

  @override
  Widget build(BuildContext context) {
    final dm = context.watch<DeviceManager>();
    final store = context.watch<LayoutStore>();
    final live = context.read<AppServices>().live;
    final units = context.watch<AppSettings>().units;
    final alerts = context.read<AppServices>().alerts;
    final s = dm.session;
    final isGauge = dm.info?.isGauge ?? false;
    if (s != null && isGauge && _loadedFor != dm.connected!.id) {
      _loadScreens(s, dm.connected!.id);
    }
    if (s == null && _loadedFor != null) {
      _loadedFor = null;
      _screens = null;
    }
    live.setDemand('gauges', {for (final l in [...store.builtins, ...store.userLayouts]) ...l.channelKeys});

    Widget thumb(Layout l, {bool user = false}) => _Thumb(
          layout: l,
          live: live,
          units: units,
          alerts: alerts,
          badge: user ? 'MINE' : null,
          onTap: () => _openEditor(context, l),
        );

    return Scaffold(
      appBar: AppBar(title: const Text('Gauges'), actions: [
        IconButton(
          tooltip: 'New layout',
          icon: const Icon(Icons.add_circle_outline),
          onPressed: () => _openEditor(
              context, Layout(name: 'My screen', widgets: [LayoutWidget.create('arc'), LayoutWidget.create('value')])),
        ),
      ]),
      body: CustomScrollView(slivers: [
        if (s != null && isGauge) ...[
          SliverToBoxAdapter(
            child: SectionLabel('Pages on ${dm.info!.name}',
                trailing: _dirty
                    ? FilledButton(onPressed: () => _saveOrder(context, s), child: const Text('Save order'))
                    : null),
          ),
          if (_err != null)
            SliverToBoxAdapter(
                child: Padding(
                    padding: const EdgeInsets.symmetric(horizontal: 20),
                    child: Text(_err!, style: const TextStyle(color: HaloColors.crit)))),
          if (_screens == null)
            const SliverToBoxAdapter(child: Center(child: CircularProgressIndicator()))
          else
            SliverToBoxAdapter(
              child: SizedBox(
                height: 150,
                child: ReorderableListView.builder(
                  scrollDirection: Axis.horizontal,
                  padding: const EdgeInsets.symmetric(horizontal: 12),
                  itemCount: _screens!.length,
                  onReorderItem: (a, b) => setState(() {
                    _screens!.insert(b, _screens!.removeAt(a));
                    _dirty = true;
                  }),
                  itemBuilder: (context, i) {
                    final path = _screens![i];
                    final stem = path.split('/').last.replaceAll('.json', '');
                    final l = store.byStem(stem);
                    return Padding(
                      key: ValueKey('$path#$i'),
                      padding: const EdgeInsets.symmetric(horizontal: 4),
                      child: SizedBox(
                        width: 104,
                        child: Column(children: [
                          Stack(children: [
                            SizedBox(
                              width: 96,
                              height: 96,
                              child: l == null
                                  ? const CircleAvatar(backgroundColor: HaloColors.surface2, child: Icon(Icons.help_outline))
                                  : GaugePreview(layout: l, live: live, units: units, alerts: alerts),
                            ),
                            Positioned(
                              right: 0,
                              top: 0,
                              child: InkWell(
                                onTap: () => setState(() {
                                  _screens!.removeAt(i);
                                  _dirty = true;
                                }),
                                child: const CircleAvatar(
                                    radius: 11,
                                    backgroundColor: HaloColors.surface2,
                                    child: Icon(Icons.close, size: 14)),
                              ),
                            ),
                          ]),
                          const SizedBox(height: 6),
                          Text('${i + 1}. ${l?.name ?? stem}',
                              maxLines: 1, overflow: TextOverflow.ellipsis, style: const TextStyle(fontSize: 12)),
                        ]),
                      ),
                    );
                  },
                ),
              ),
            ),
          const SliverToBoxAdapter(
            child: Padding(
              padding: EdgeInsets.fromLTRB(20, 0, 20, 4),
              child: Text('Long-press and drag to reorder. Open a layout below and "Send to gauge" to add a page.',
                  style: TextStyle(color: HaloColors.sub, fontSize: 12)),
            ),
          ),
        ],
        if (store.userLayouts.isNotEmpty) ...[
          const SliverToBoxAdapter(child: SectionLabel('My layouts')),
          _grid([for (final l in store.userLayouts) thumb(l, user: true)]),
        ],
        const SliverToBoxAdapter(child: SectionLabel('Built-in')),
        _grid([for (final l in store.builtins) thumb(l)]),
        const SliverToBoxAdapter(child: SizedBox(height: 24)),
      ]),
    );
  }

  Widget _grid(List<Widget> children) => SliverPadding(
        padding: const EdgeInsets.symmetric(horizontal: 16),
        sliver: SliverGrid(
          gridDelegate: const SliverGridDelegateWithMaxCrossAxisExtent(
              maxCrossAxisExtent: 180, mainAxisSpacing: 14, crossAxisSpacing: 14, childAspectRatio: 0.82),
          delegate: SliverChildListDelegate(children),
        ),
      );

  Future<void> _saveOrder(BuildContext context, HaloSession s) async {
    try {
      await s.set('screens', _screens);
      setState(() => _dirty = false);
      if (context.mounted) {
        ScaffoldMessenger.of(context).showSnackBar(const SnackBar(content: Text('Page order saved on gauge')));
      }
    } catch (e) {
      if (context.mounted) {
        ScaffoldMessenger.of(context).showSnackBar(SnackBar(content: Text('Failed: $e')));
      }
    }
  }

  Future<void> _openEditor(BuildContext context, Layout l) async {
    await Navigator.of(context).push(MaterialPageRoute<void>(builder: (_) => LayoutEditorScreen(layout: l.copy())));
    final dm = context.mounted ? context.read<DeviceManager>() : null;
    final s = dm?.session;
    if (s != null && (dm!.info?.isGauge ?? false)) _loadScreens(s, dm.connected!.id);
  }
}

class _Thumb extends StatelessWidget {
  final Layout layout;
  final LiveData live;
  final DisplayUnits units;
  final AlertLimits alerts;
  final String? badge;
  final VoidCallback onTap;
  const _Thumb(
      {required this.layout,
      required this.live,
      required this.units,
      required this.alerts,
      required this.onTap,
      this.badge});

  @override
  Widget build(BuildContext context) => InkWell(
        borderRadius: BorderRadius.circular(18),
        onTap: onTap,
        child: Container(
          padding: const EdgeInsets.all(10),
          decoration: BoxDecoration(
            color: HaloColors.surface,
            borderRadius: BorderRadius.circular(18),
            border: Border.all(color: HaloColors.outline),
          ),
          child: Column(children: [
            Expanded(child: GaugePreview(layout: layout, live: live, units: units, alerts: alerts)),
            const SizedBox(height: 8),
            Row(children: [
              Expanded(
                  child: Text(layout.name,
                      maxLines: 1, overflow: TextOverflow.ellipsis, style: const TextStyle(fontWeight: FontWeight.w600))),
              if (badge != null)
                Text(badge!, style: const TextStyle(fontSize: 10, color: HaloColors.accent, fontWeight: FontWeight.w700)),
            ]),
          ]),
        ),
      );
}

/// Sends a layout file to the gauge and appends it to `screens`.
Future<void> sendLayoutToGauge(HaloSession s, Layout l, {Progress? onProgress}) async {
  final bytes = Uint8List.fromList(utf8.encode(l.encode(pretty: false)));
  await s.writeFile(l.devicePath, bytes, onProgress: onProgress);
  final cur = await s.get('screens');
  final list = (cur as List?)?.map((e) => e.toString()).toList() ?? <String>[];
  if (!list.contains(l.devicePath)) {
    if (list.length >= Layout.maxScreensPerGauge) {
      throw StateError('Gauge already has ${Layout.maxScreensPerGauge} pages');
    }
    list.add(l.devicePath);
  }
  await s.set('screens', list);
}
