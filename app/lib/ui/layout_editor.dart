import 'package:material_ui/material_ui.dart';
import 'package:provider/provider.dart';

import '../app.dart';
import '../gen/channels_gen.dart';
import '../protocol/layout.dart';
import '../state/app_settings.dart';
import '../state/device_manager.dart';
import '../state/stores.dart';
import 'gauges_screen.dart';
import 'layout_painter.dart';
import 'theme.dart';

class LayoutEditorScreen extends StatefulWidget {
  final Layout layout;
  final int? initialSelection;
  const LayoutEditorScreen({super.key, required this.layout, this.initialSelection});

  @override
  State<LayoutEditorScreen> createState() => _LayoutEditorScreenState();
}

class _LayoutEditorScreenState extends State<LayoutEditorScreen> {
  late Layout l = widget.layout;
  late int? sel = widget.initialSelection;
  int rev = 0;
  bool dirty = false;

  void _edit(VoidCallback f) => setState(() {
        f();
        rev++;
        dirty = true;
      });

  @override
  Widget build(BuildContext context) {
    final live = context.read<AppServices>().live;
    final units = context.watch<AppSettings>().units;
    final alerts = context.read<AppServices>().alerts;
    final dm = context.watch<DeviceManager>();
    live.setDemand('editor', l.channelKeys);
    final problems = l.validate();
    final w = sel != null && sel! < l.widgets.length ? l.widgets[sel!] : null;

    return Scaffold(
      appBar: AppBar(
        title: GestureDetector(onTap: _rename, child: Text(l.name)),
        actions: [
          IconButton(tooltip: 'Rename', onPressed: _rename, icon: const Icon(Icons.edit_outlined)),
          IconButton(tooltip: 'Save', onPressed: _save, icon: Icon(dirty ? Icons.save : Icons.save_outlined)),
          PopupMenuButton<String>(
            onSelected: (v) {
              if (v == 'json') _showJson();
              if (v == 'delete') _deleteLayout();
            },
            itemBuilder: (_) => [
              const PopupMenuItem(value: 'json', child: Text('View JSON')),
              if (context.read<LayoutStore>().isUser(l.fileStem))
                const PopupMenuItem(value: 'delete', child: Text('Delete my layout')),
            ],
          ),
        ],
      ),
      body: Column(children: [
        Padding(
          padding: const EdgeInsets.fromLTRB(36, 4, 36, 8),
          child: LayoutBuilder(builder: (context, c) {
            final side = c.maxWidth.clamp(0.0, 360.0);
            final scale = side / Layout.canvas;
            Offset toCanvas(Offset p) => p / scale;
            return Center(
              child: SizedBox(
                width: side,
                height: side,
                child: GestureDetector(
                  onTapDown: (d) => setState(() => sel = LayoutPainter.hitWidget(l, toCanvas(d.localPosition), units)),
                  onPanStart: (d) {
                    final hit = LayoutPainter.hitWidget(l, toCanvas(d.localPosition), units);
                    if (hit != null) setState(() => sel = hit);
                  },
                  onPanUpdate: (d) {
                    final cur = sel == null ? null : l.widgets[sel!];
                    if (cur == null || !cur.hasXY) return;
                    _edit(() {
                      cur.x = ((cur.x ?? 233) + d.delta.dx / scale).clamp(0, Layout.canvas).roundToDouble();
                      cur.y = ((cur.y ?? 233) + d.delta.dy / scale).clamp(0, Layout.canvas).roundToDouble();
                    });
                  },
                  child: GaugePreview(layout: l, live: live, units: units, alerts: alerts, selected: sel, revision: rev),
                ),
              ),
            );
          }),
        ),
        if (problems.isNotEmpty)
          Padding(
            padding: const EdgeInsets.symmetric(horizontal: 16),
            child: Text(problems.join(' · '), style: const TextStyle(color: HaloColors.warn, fontSize: 12)),
          ),
        Padding(
          padding: const EdgeInsets.symmetric(horizontal: 12),
          child: Row(children: [
            Expanded(
              child: SizedBox(
                height: 40,
                child: ListView(scrollDirection: Axis.horizontal, children: [
                  for (var i = 0; i < l.widgets.length; i++)
                    Padding(
                      padding: const EdgeInsets.only(right: 6),
                      child: ChoiceChip(
                        label: Text(_chipLabel(l.widgets[i])),
                        selected: sel == i,
                        showCheckmark: false,
                        selectedColor: HaloColors.accent.withValues(alpha: 0.25),
                        onSelected: (_) => setState(() => sel = i),
                      ),
                    ),
                ]),
              ),
            ),
            PopupMenuButton<String>(
              tooltip: 'Add widget',
              icon: const Icon(Icons.add_circle, color: HaloColors.accent),
              onSelected: (t) => _edit(() {
                if (t == 'app') l.widgets.clear();
                l.widgets.add(LayoutWidget.create(t));
                sel = l.widgets.length - 1;
              }),
              itemBuilder: (_) => [for (final t in widgetTypes) PopupMenuItem(value: t, child: Text(t))],
            ),
          ]),
        ),
        const Divider(),
        Expanded(
          child: w == null
              ? const Center(
                  child: Text('Tap a widget on the gauge to edit it.\nDrag to move.',
                      textAlign: TextAlign.center, style: TextStyle(color: HaloColors.sub)))
              : _Props(
                  key: ValueKey('props$sel-${w.type}'),
                  w: w,
                  onChanged: () => _edit(() {}),
                  onDelete: () => _edit(() {
                    l.widgets.removeAt(sel!);
                    sel = null;
                  }),
                  onMove: (d) => _edit(() {
                    final i = sel!, j = (i + d).clamp(0, l.widgets.length - 1);
                    l.widgets.insert(j, l.widgets.removeAt(i));
                    sel = j;
                  }),
                ),
        ),
        SafeArea(
          top: false,
          child: Padding(
            padding: const EdgeInsets.fromLTRB(16, 4, 16, 8),
            child: Row(children: [
              Expanded(
                child: OutlinedButton.icon(
                    onPressed: _save, icon: const Icon(Icons.save_alt), label: const Text('Save')),
              ),
              const SizedBox(width: 12),
              Expanded(
                child: FilledButton.icon(
                  onPressed: dm.session != null && (dm.info?.isGauge ?? false) ? _send : null,
                  icon: const Icon(Icons.send_to_mobile),
                  label: const Text('Send to gauge'),
                ),
              ),
            ]),
          ),
        ),
      ]),
    );
  }

  String _chipLabel(LayoutWidget w) {
    final what = w.type == 'label' ? w.text : (w.ch ?? (w.type == 'app' ? w.app : ''));
    return what.isEmpty ? w.type : '${w.type} · $what';
  }

  Future<void> _rename() async {
    final c = TextEditingController(text: l.name);
    final name = await showDialog<String>(
      context: context,
      builder: (ctx) => AlertDialog(
        title: const Text('Layout name'),
        content: TextField(controller: c, autofocus: true),
        actions: [
          TextButton(onPressed: () => Navigator.pop(ctx), child: const Text('Cancel')),
          FilledButton(onPressed: () => Navigator.pop(ctx, c.text.trim()), child: const Text('OK')),
        ],
      ),
    );
    if (name != null && name.isNotEmpty) _edit(() => l.name = name);
  }

  Future<void> _save() async {
    await context.read<LayoutStore>().save(l);
    setState(() => dirty = false);
    if (mounted) {
      ScaffoldMessenger.of(context).showSnackBar(SnackBar(content: Text('Saved "${l.name}"')));
    }
  }

  Future<void> _deleteLayout() async {
    await context.read<LayoutStore>().delete(l.fileStem);
    if (mounted) Navigator.pop(context);
  }

  void _showJson() => showModalBottomSheet<void>(
        context: context,
        isScrollControlled: true,
        backgroundColor: HaloColors.surface,
        builder: (_) => DraggableScrollableSheet(
          expand: false,
          builder: (_, sc) => SingleChildScrollView(
            controller: sc,
            padding: const EdgeInsets.all(16),
            child: SelectableText(l.encode(),
                style: const TextStyle(fontFamily: 'monospace', fontSize: 12, color: HaloColors.sub)),
          ),
        ),
      );

  Future<void> _send() async {
    final s = context.read<DeviceManager>().session;
    if (s == null) return;
    final problems = l.validate();
    if (problems.isNotEmpty) {
      ScaffoldMessenger.of(context).showSnackBar(SnackBar(content: Text(problems.first)));
      return;
    }
    final progress = ValueNotifier<double>(0);
    showDialog<void>(
      context: context,
      barrierDismissible: false,
      builder: (_) => AlertDialog(
        title: Text('Sending "${l.name}"'),
        content: ValueListenableBuilder<double>(
          valueListenable: progress,
          builder: (_, v, _) => Column(mainAxisSize: MainAxisSize.min, children: [
            LinearProgressIndicator(value: v),
            const SizedBox(height: 8),
            Text(l.devicePath, style: const TextStyle(color: HaloColors.sub, fontSize: 12)),
          ]),
        ),
      ),
    );
    String msg;
    try {
      final store = context.read<LayoutStore>();
      await sendLayoutToGauge(s, l, onProgress: (d, t) => progress.value = t == 0 ? 1 : d / t);
      await store.save(l);
      dirty = false;
      msg = 'Sent to gauge as ${l.devicePath}';
    } catch (e) {
      msg = 'Send failed: $e';
    }
    if (!mounted) return;
    Navigator.of(context).pop();
    ScaffoldMessenger.of(context).showSnackBar(SnackBar(content: Text(msg)));
    setState(() {});
  }
}

/// Property panel for one widget.
class _Props extends StatefulWidget {
  final LayoutWidget w;
  final VoidCallback onChanged;
  final VoidCallback onDelete;
  final void Function(int) onMove;
  const _Props({super.key, required this.w, required this.onChanged, required this.onDelete, required this.onMove});

  @override
  State<_Props> createState() => _PropsState();
}

class _PropsState extends State<_Props> {
  LayoutWidget get w => widget.w;

  void _set(void Function() f) {
    setState(f);
    widget.onChanged();
  }

  @override
  Widget build(BuildContext context) {
    final t = w.type;
    final hasCh = ['arc', 'value', 'unit', 'bar', 'graph', 'peak'].contains(t);
    final hasRange = ['arc', 'value', 'bar', 'bars', 'graph'].contains(t);
    final hasFont = ['value', 'unit', 'label', 'gear', 'peak'].contains(t);
    return ListView(padding: const EdgeInsets.fromLTRB(16, 8, 16, 16), children: [
      Row(children: [
        Text(t.toUpperCase(),
            style: const TextStyle(letterSpacing: 1.4, fontWeight: FontWeight.w700, color: HaloColors.accent)),
        const Spacer(),
        IconButton(tooltip: 'Send backward', onPressed: () => widget.onMove(-1), icon: const Icon(Icons.arrow_back)),
        IconButton(tooltip: 'Bring forward', onPressed: () => widget.onMove(1), icon: const Icon(Icons.arrow_forward)),
        IconButton(
            tooltip: 'Delete widget',
            onPressed: widget.onDelete,
            icon: const Icon(Icons.delete_outline, color: HaloColors.crit)),
      ]),
      if (!w.known)
        const Text('Unknown widget type: kept in the file, not drawn.', style: TextStyle(color: HaloColors.warn)),
      if (t == 'label')
        _TextField(label: 'Text', value: w.text, onChanged: (v) => _set(() => w.text = v)),
      if (hasCh) _ChannelPicker(label: 'Channel', value: w.ch, onChanged: (v) => _set(() => w.ch = v)),
      if (t == 'arc')
        _ChannelPicker(
            label: 'Marker channel',
            value: w.marker,
            allowNone: true,
            onChanged: (v) => _set(() => v == null ? w.raw.remove('marker') : w.raw['marker'] = v)),
      if (t == 'bars') _MultiChannel(value: w.chs, onChanged: (v) => _set(() => w.chs = v)),
      if (t == 'app')
        _Row('App',
            DropdownButton<String>(
              value: appNames.contains(w.app) ? w.app : null,
              items: [for (final a in appNames) DropdownMenuItem(value: a, child: Text(a))],
              onChanged: (v) => _set(() => w.raw['app'] = v),
            )),
      if (t != 'app' && t != 'bars' && t != 'shift')
        _ColorPicker(value: w.color, onChanged: (v) => _set(() => w.color = v)),
      if (hasFont)
        _Row(
            'Font',
            SegmentedButton<String>(
              segments: [for (final f in fontSizes.keys) ButtonSegment(value: f, label: Text(f))],
              selected: {w.font},
              showSelectedIcon: false,
              onSelectionChanged: (v) => _set(() => w.font = v.first),
            )),
      if (hasFont)
        _Row(
            'Align',
            SegmentedButton<String>(
              segments: const [
                ButtonSegment(value: 'l', icon: Icon(Icons.format_align_left)),
                ButtonSegment(value: 'c', icon: Icon(Icons.format_align_center)),
                ButtonSegment(value: 'r', icon: Icon(Icons.format_align_right)),
              ],
              selected: {w.align},
              showSelectedIcon: false,
              onSelectionChanged: (v) => _set(() => w.raw['align'] = v.first),
            )),
      if (t == 'value' || t == 'peak' || t == 'bars')
        _Slider('Decimals', (w.dec ?? 0).toDouble(), 0, 3, (v) => _set(() => w.raw['dec'] = v.round()), divisions: 3),
      if (hasRange) ...[
        Row(children: [
          Expanded(child: _NumField(label: 'Min', value: w.min, onChanged: (v) => _set(() => w.min = v))),
          const SizedBox(width: 8),
          Expanded(child: _NumField(label: 'Max', value: w.max, onChanged: (v) => _set(() => w.max = v))),
        ]),
        Row(children: [
          Expanded(child: _NumField(label: 'Warn', value: w.warn, onChanged: (v) => _set(() => w.warn = v))),
          const SizedBox(width: 8),
          Expanded(child: _NumField(label: 'Crit', value: w.crit, onChanged: (v) => _set(() => w.crit = v))),
        ]),
        const Padding(
          padding: EdgeInsets.only(top: 2, bottom: 6),
          child: Text('Display units. Empty = channel default / alert settings.',
              style: TextStyle(color: HaloColors.sub, fontSize: 11)),
        ),
      ],
      if (w.hasXY) ...[
        _Slider('X', w.x ?? 233, 0, 466, (v) => _set(() => w.x = v.roundToDouble())),
        _Slider('Y', w.y ?? 233, 0, 466, (v) => _set(() => w.y = v.roundToDouble())),
      ],
      if (t == 'arc' || t == 'shift') _Slider('Radius', w.r ?? 222, 60, 233, (v) => _set(() => w.r = v.roundToDouble())),
      if (t == 'arc') ...[
        _Slider('Width', w.w ?? 14, 2, 40, (v) => _set(() => w.w = v.roundToDouble())),
        _Slider('Start°', w.start, 0, 360, (v) => _set(() => w.raw['start'] = v.round())),
        _Slider('Sweep°', w.sweep, 30, 360, (v) => _set(() => w.raw['sweep'] = v.round())),
        _NumField(
            label: 'Major tick step (value units)',
            value: w.ticks,
            onChanged: (v) => _set(() => v == null ? w.raw.remove('ticks') : w.raw['ticks'] = v)),
        SwitchListTile(
            contentPadding: EdgeInsets.zero,
            title: const Text('Tick labels'),
            value: w.labels,
            onChanged: (v) => _set(() => w.raw['labels'] = v)),
        SwitchListTile(
            contentPadding: EdgeInsets.zero,
            title: const Text('Peak marker'),
            value: w.peak,
            onChanged: (v) => _set(() => w.raw['peak'] = v)),
      ],
      if (t == 'bar' || t == 'graph' || t == 'bars') ...[
        _Slider('Width', w.w ?? 200, 4, 466, (v) => _set(() => w.w = v.roundToDouble())),
        _Slider('Height', w.h ?? 10, 2, 300, (v) => _set(() => w.h = v.roundToDouble())),
      ],
      if (t == 'bar')
        SwitchListTile(
            contentPadding: EdgeInsets.zero,
            title: const Text('Vertical'),
            value: w.vertical,
            onChanged: (v) => _set(() => w.raw['vertical'] = v)),
      if (t == 'bars') _Slider('Gap', w.gap, 0, 60, (v) => _set(() => w.raw['gap'] = v.round())),
      if (t == 'graph') _Slider('Seconds', w.seconds, 2, 60, (v) => _set(() => w.raw['seconds'] = v.round())),
    ]);
  }
}

class _Row extends StatelessWidget {
  final String label;
  final Widget child;
  const _Row(this.label, this.child);
  @override
  Widget build(BuildContext context) => Padding(
        padding: const EdgeInsets.symmetric(vertical: 6),
        child: Row(children: [
          SizedBox(width: 72, child: Text(label, style: const TextStyle(color: HaloColors.sub))),
          Expanded(child: Align(alignment: Alignment.centerLeft, child: child)),
        ]),
      );
}

class _Slider extends StatelessWidget {
  final String label;
  final double value, min, max;
  final ValueChanged<double> onChanged;
  final int? divisions;
  const _Slider(this.label, this.value, this.min, this.max, this.onChanged, {this.divisions});
  @override
  Widget build(BuildContext context) => Row(children: [
        SizedBox(width: 72, child: Text(label, style: const TextStyle(color: HaloColors.sub))),
        Expanded(
          child: Slider(
              value: value.clamp(min, max), min: min, max: max, divisions: divisions, onChanged: onChanged),
        ),
        SizedBox(
            width: 44,
            child: Text(value.toStringAsFixed(value == value.roundToDouble() ? 0 : 1), textAlign: TextAlign.right)),
      ]);
}

class _TextField extends StatelessWidget {
  final String label;
  final String value;
  final ValueChanged<String> onChanged;
  const _TextField({required this.label, required this.value, required this.onChanged});
  @override
  Widget build(BuildContext context) => Padding(
        padding: const EdgeInsets.symmetric(vertical: 6),
        child: TextFormField(
          initialValue: value,
          decoration: InputDecoration(labelText: label),
          onChanged: onChanged,
        ),
      );
}

class _NumField extends StatelessWidget {
  final String label;
  final double? value;
  final ValueChanged<double?> onChanged;
  const _NumField({required this.label, required this.value, required this.onChanged});
  @override
  Widget build(BuildContext context) => Padding(
        padding: const EdgeInsets.symmetric(vertical: 6),
        child: TextFormField(
          initialValue: value == null ? '' : _trim(value!),
          keyboardType: const TextInputType.numberWithOptions(decimal: true, signed: true),
          decoration: InputDecoration(labelText: label, hintText: 'default'),
          onChanged: (s) => onChanged(s.trim().isEmpty ? null : double.tryParse(s.trim())),
        ),
      );
  static String _trim(double v) => v == v.roundToDouble() ? v.round().toString() : v.toString();
}

class _ChannelPicker extends StatelessWidget {
  final String label;
  final String? value;
  final bool allowNone;
  final ValueChanged<String?> onChanged;
  const _ChannelPicker({required this.label, required this.value, required this.onChanged, this.allowNone = false});
  @override
  Widget build(BuildContext context) => _Row(
        label,
        DropdownButton<String?>(
          isExpanded: true,
          value: Channels.byKey.containsKey(value) ? value : null,
          items: [
            if (allowNone) const DropdownMenuItem<String?>(value: null, child: Text('none')),
            for (final c in Channels.all) DropdownMenuItem<String?>(value: c.key, child: Text('${c.name} (${c.key})')),
          ],
          onChanged: onChanged,
        ),
      );
}

class _MultiChannel extends StatelessWidget {
  final List<String> value;
  final ValueChanged<List<String>> onChanged;
  const _MultiChannel({required this.value, required this.onChanged});
  @override
  Widget build(BuildContext context) => Padding(
        padding: const EdgeInsets.symmetric(vertical: 6),
        child: Wrap(spacing: 6, runSpacing: 6, children: [
          for (final c in Channels.all)
            FilterChip(
              label: Text(c.key),
              selected: value.contains(c.key),
              onSelected: (s) => onChanged(s ? [...value, c.key] : value.where((k) => k != c.key).toList()),
            ),
        ]),
      );
}

class _ColorPicker extends StatelessWidget {
  final String? value;
  final ValueChanged<String?> onChanged;
  const _ColorPicker({required this.value, required this.onChanged});

  static const _custom = ['#FFFFFF', '#00FFC8', '#B04CFF', '#FF5FA2', '#7CFF00'];

  @override
  Widget build(BuildContext context) => _Row(
        'Colour',
        Wrap(spacing: 8, runSpacing: 8, children: [
          for (final n in [...themeColorNames, ..._custom])
            Tooltip(
              message: n,
              child: InkWell(
                onTap: () => onChanged(n),
                customBorder: const CircleBorder(),
                child: Container(
                  width: 28,
                  height: 28,
                  decoration: BoxDecoration(
                    shape: BoxShape.circle,
                    color: HaloColors.parse(n),
                    border: Border.all(
                        color: value == n ? HaloColors.accent : HaloColors.outline, width: value == n ? 3 : 1),
                  ),
                  child: themeColorNames.contains(n)
                      ? Center(
                          child: Text(n[0].toUpperCase(),
                              style: TextStyle(
                                  fontSize: 10,
                                  fontWeight: FontWeight.w800,
                                  color: n == 'dim' || n == 'sub' ? Colors.white : Colors.black)))
                      : null,
                ),
              ),
            ),
        ]),
      );
}
