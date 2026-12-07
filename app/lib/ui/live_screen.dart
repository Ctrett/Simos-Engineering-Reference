import 'package:material_ui/material_ui.dart';
import 'package:provider/provider.dart';

import '../app.dart';
import '../gen/channels_gen.dart';
import '../protocol/units.dart';
import '../state/app_settings.dart';
import '../state/device_manager.dart';
import '../state/live_data.dart';
import 'theme.dart';

class LiveScreen extends StatefulWidget {
  const LiveScreen({super.key});
  @override
  State<LiveScreen> createState() => _LiveScreenState();
}

class _LiveScreenState extends State<LiveScreen> {
  @override
  Widget build(BuildContext context) {
    final settings = context.watch<AppSettings>();
    final dm = context.watch<DeviceManager>();
    final live = context.read<AppServices>().live;
    final services = context.read<AppServices>();
    live.setDemand('live', settings.liveTiles.toSet());
    final source = dm.connected == null ? 'Simulated data' : (dm.info?.name ?? dm.connected!.name);
    return Scaffold(
      appBar: AppBar(
        title: Column(crossAxisAlignment: CrossAxisAlignment.start, children: [
          const Text('Live'),
          Row(children: [
            Container(
              width: 7,
              height: 7,
              decoration: BoxDecoration(
                  shape: BoxShape.circle, color: dm.connected == null ? HaloColors.warn : HaloColors.ok),
            ),
            const SizedBox(width: 6),
            Text(source, style: const TextStyle(fontSize: 12, color: HaloColors.sub)),
          ]),
        ]),
        actions: [
          IconButton(
              tooltip: 'Reset peaks', onPressed: live.resetPeaks, icon: const Icon(Icons.restart_alt)),
          IconButton(
              tooltip: 'Units', onPressed: () => showUnitsSheet(context), icon: const Icon(Icons.straighten)),
          IconButton(
              tooltip: 'Choose channels',
              onPressed: () => _pickTiles(context, settings),
              icon: const Icon(Icons.dashboard_customize_outlined)),
        ],
      ),
      body: AnimatedBuilder(
        animation: live,
        builder: (context, _) => LayoutBuilder(builder: (context, c) {
          final cols = c.maxWidth > 700 ? 4 : 2;
          return GridView.builder(
            padding: const EdgeInsets.fromLTRB(12, 8, 12, 24),
            gridDelegate: SliverGridDelegateWithFixedCrossAxisCount(
                crossAxisCount: cols, mainAxisSpacing: 10, crossAxisSpacing: 10, childAspectRatio: 1.32),
            itemCount: settings.liveTiles.length,
            itemBuilder: (context, i) {
              final ch = Channels.byKey[settings.liveTiles[i]];
              if (ch == null) return const SizedBox();
              return LiveTile(channel: ch, live: live, units: settings.units, alerts: services.alerts);
            },
          );
        }),
      ),
    );
  }

  Future<void> _pickTiles(BuildContext context, AppSettings settings) async {
    final sel = List.of(settings.liveTiles);
    await showModalBottomSheet<void>(
      context: context,
      isScrollControlled: true,
      backgroundColor: HaloColors.surface,
      builder: (context) => StatefulBuilder(
        builder: (context, setS) => DraggableScrollableSheet(
          expand: false,
          initialChildSize: 0.75,
          builder: (context, scroll) => ListView(controller: scroll, children: [
            const SectionLabel('Channels on the live screen'),
            for (final c in Channels.all)
              CheckboxListTile(
                value: sel.contains(c.key),
                title: Text(c.name),
                subtitle: Text(c.formula == null ? c.key : '${c.key} = ${c.formula}',
                    style: const TextStyle(color: HaloColors.sub, fontSize: 12)),
                onChanged: (v) => setS(() => v == true ? sel.add(c.key) : sel.remove(c.key)),
              ),
          ]),
        ),
      ),
    );
    settings.liveTiles = sel;
  }
}

Future<void> showUnitsSheet(BuildContext context) => showModalBottomSheet<void>(
      context: context,
      backgroundColor: HaloColors.surface,
      builder: (context) {
        final s = context.watch<AppSettings>();
        final u = s.units;
        Widget seg<T extends Enum>(String title, List<T> values, T cur, String Function(T) label,
                void Function(T) set) =>
            Padding(
              padding: const EdgeInsets.fromLTRB(20, 8, 20, 8),
              child: Row(children: [
                SizedBox(width: 90, child: Text(title, style: const TextStyle(color: HaloColors.sub))),
                Expanded(
                  child: SegmentedButton<T>(
                    segments: [for (final v in values) ButtonSegment(value: v, label: Text(label(v)))],
                    selected: {cur},
                    showSelectedIcon: false,
                    onSelectionChanged: (x) => set(x.first),
                  ),
                ),
              ]),
            );
        return SafeArea(
          child: Column(mainAxisSize: MainAxisSize.min, children: [
            const SectionLabel('Display units'),
            seg<PressureUnit>('Pressure', PressureUnit.values, u.pressure,
                (v) => const {PressureUnit.psi: 'psi', PressureUnit.bar: 'bar', PressureUnit.kpa: 'kPa'}[v]!,
                (v) => s.units = u.copyWith(pressure: v)),
            seg<TempUnit>('Temp', TempUnit.values, u.temp, (v) => v == TempUnit.f ? '°F' : '°C',
                (v) => s.units = u.copyWith(temp: v)),
            seg<SpeedUnit>('Speed', SpeedUnit.values, u.speed, (v) => v == SpeedUnit.mph ? 'mph' : 'km/h',
                (v) => s.units = u.copyWith(speed: v)),
            const SizedBox(height: 16),
          ]),
        );
      },
    );

class LiveTile extends StatelessWidget {
  final ChannelInfo channel;
  final LiveData live;
  final DisplayUnits units;
  final Map<String, ({double? warn, double? crit})> alerts;
  const LiveTile(
      {super.key, required this.channel, required this.live, required this.units, this.alerts = const {}});

  @override
  Widget build(BuildContext context) {
    final base = live.value(channel.id);
    final v = base == null ? null : units.toDisplay(channel.unit, base);
    final dec = units.decimals(channel);
    final a = alerts[channel.key];
    var color = HaloColors.text;
    if (base != null && a != null) {
      if (a.crit != null && base >= a.crit!) {
        color = HaloColors.crit;
      } else if (a.warn != null && base >= a.warn!) {
        color = HaloColors.warn;
      }
    }
    String text;
    if (v == null) {
      text = '--';
    } else if (channel.unit == Unit.gear) {
      text = v.round() == 0 ? 'N' : '${v.round()}';
    } else {
      text = v.toStringAsFixed(dec);
    }
    final peak = live.peak(channel.id);
    final unit = units.label(channel.unit);
    return Container(
      padding: const EdgeInsets.fromLTRB(14, 12, 14, 10),
      decoration: BoxDecoration(
        color: HaloColors.surface,
        borderRadius: BorderRadius.circular(18),
        border: Border.all(color: color == HaloColors.text ? HaloColors.outline : color.withValues(alpha: 0.6)),
      ),
      child: Column(crossAxisAlignment: CrossAxisAlignment.start, children: [
        Row(children: [
          Expanded(
            child: Text(channel.name.toUpperCase(),
                maxLines: 1,
                overflow: TextOverflow.ellipsis,
                style: const TextStyle(
                    fontSize: 11, letterSpacing: 1.1, color: HaloColors.sub, fontWeight: FontWeight.w600)),
          ),
          if (peak != null && channel.unit != Unit.gear)
            Text('max ${units.toDisplay(channel.unit, peak).toStringAsFixed(dec)}',
                style: const TextStyle(fontSize: 11, color: HaloColors.warn)),
        ]),
        const Spacer(),
        Row(crossAxisAlignment: CrossAxisAlignment.baseline, textBaseline: TextBaseline.alphabetic, children: [
          Flexible(
            child: FittedBox(
              fit: BoxFit.scaleDown,
              alignment: Alignment.centerLeft,
              child: Text(text,
                  style: TextStyle(
                      fontFamily: fontDigits,
                      fontSize: 40,
                      height: 1,
                      fontWeight: FontWeight.w700,
                      color: color,
                      fontFeatures: const [FontFeature.tabularFigures()])),
            ),
          ),
          const SizedBox(width: 6),
          Text(unit, style: const TextStyle(fontSize: 13, color: HaloColors.sub)),
        ]),
        const SizedBox(height: 8),
        SizedBox(
          height: 22,
          child: CustomPaint(
            size: Size.infinite,
            painter: _Spark(live.history(channel.id, 20).toList(), channel, live.now,
                color == HaloColors.text ? HaloColors.accent : color),
          ),
        ),
      ]),
    );
  }
}

class _Spark extends CustomPainter {
  final List<Sample> s;
  final ChannelInfo ch;
  final double now;
  final Color color;
  _Spark(this.s, this.ch, this.now, this.color);

  @override
  void paint(Canvas canvas, Size size) {
    if (s.length < 2) return;
    var lo = ch.min ?? double.infinity, hi = ch.max ?? double.negativeInfinity;
    if (ch.min == null || ch.max == null) {
      for (final x in s) {
        if (x.v.isNaN) continue;
        if (x.v < lo) lo = x.v;
        if (x.v > hi) hi = x.v;
      }
    }
    if (!(hi > lo)) hi = lo + 1;
    final p = Path();
    var first = true;
    for (final x in s) {
      if (x.v.isNaN) continue;
      final dx = size.width - (now - x.t) / 20 * size.width;
      final dy = size.height - ((x.v - lo) / (hi - lo)).clamp(0.0, 1.0) * size.height;
      if (first) {
        p.moveTo(dx, dy);
        first = false;
      } else {
        p.lineTo(dx, dy);
      }
    }
    canvas.drawPath(
        p,
        Paint()
          ..style = PaintingStyle.stroke
          ..strokeWidth = 1.6
          ..color = color.withValues(alpha: 0.85));
  }

  @override
  bool shouldRepaint(_Spark old) => true;
}
