import 'package:flutter_map/flutter_map.dart';
import 'package:latlong2/latlong.dart' hide Path;
import 'package:material_ui/material_ui.dart';
import 'package:provider/provider.dart';
import 'package:share_plus/share_plus.dart';

import '../protocol/log_csv.dart';
import '../protocol/units.dart';
import '../state/app_settings.dart';
import '../state/stores.dart';
import 'theme.dart';

const seriesColors = [
  HaloColors.accent,
  HaloColors.warn,
  HaloColors.ok,
  Color(0xFFFF5FA2),
  Color(0xFFB04CFF),
  Color(0xFFE6E6E6),
];

class LogViewerScreen extends StatefulWidget {
  final LocalLog? log;
  final HaloLog? parsed; // for tests / screenshots
  final String? title;
  final bool showTiles;
  final double? initialCursor;
  const LogViewerScreen(
      {super.key, this.log, this.parsed, this.title, this.showTiles = true, this.initialCursor});

  @override
  State<LogViewerScreen> createState() => _LogViewerScreenState();
}

class _LogViewerScreenState extends State<LogViewerScreen> {
  HaloLog? log;
  String? err;
  double cursor = 0;
  List<String> selected = [];

  @override
  void initState() {
    super.initState();
    if (widget.parsed != null) {
      _setLog(widget.parsed!);
    } else {
      LogStore.parseFile(widget.log!.file).then(_setLog).catchError((Object e) {
        setState(() => err = e.toString());
      });
    }
  }

  void _setLog(HaloLog l) {
    setState(() {
      log = l;
      final pref = ['boost', 'rpm', 'lambda', 'speed', 'oil_temp'];
      selected = [
        for (final k in pref)
          if (l.columns.containsKey(k)) k,
      ].take(3).toList();
      if (selected.isEmpty) selected = l.channelColumns.take(2).map((c) => c.key).toList();
      cursor = widget.initialCursor ?? (l.rows == 0 ? 0 : l.time[l.rows ~/ 3]);
    });
  }

  @override
  Widget build(BuildContext context) {
    final units = context.watch<AppSettings>().units;
    final l = log;
    final name = widget.title ?? widget.log?.name ?? 'Log';
    return Scaffold(
      appBar: AppBar(
        title: Column(crossAxisAlignment: CrossAxisAlignment.start, children: [
          Text(name, style: const TextStyle(fontSize: 18)),
          if (l != null)
            Text(
                '${l.meta['car'] ?? ''} · ${l.meta['device'] ?? ''} · ${_dur(l.duration)} · ${l.rows} rows',
                style: const TextStyle(fontSize: 12, color: HaloColors.sub)),
        ]),
        actions: [
          if (widget.log != null)
            IconButton(
              tooltip: 'Share CSV',
              icon: const Icon(Icons.ios_share),
              onPressed: () =>
                  SharePlus.instance.share(ShareParams(files: [XFile(widget.log!.file.path)], subject: name)),
            ),
        ],
      ),
      body: err != null
          ? Center(child: Text(err!, style: const TextStyle(color: HaloColors.crit)))
          : l == null
              ? const Center(child: CircularProgressIndicator())
              : _body(l, units),
    );
  }

  Widget _body(HaloLog l, DisplayUnits units) {
    final i = l.indexAt(cursor);
    return ListView(padding: const EdgeInsets.only(bottom: 24), children: [
      if (l.hasTrack)
        Padding(
          padding: const EdgeInsets.fromLTRB(16, 8, 16, 0),
          child: ClipRRect(
            borderRadius: BorderRadius.circular(18),
            child: SizedBox(height: 210, child: _TrackMap(log: l, index: i, showTiles: widget.showTiles)),
          ),
        ),
      Padding(
        padding: const EdgeInsets.fromLTRB(16, 12, 16, 0),
        child: Container(
          padding: const EdgeInsets.fromLTRB(8, 12, 8, 4),
          decoration: BoxDecoration(
            color: HaloColors.surface,
            borderRadius: BorderRadius.circular(18),
            border: Border.all(color: HaloColors.outline),
          ),
          child: Column(children: [
            Wrap(spacing: 8, runSpacing: 6, children: [
              for (var k = 0; k < selected.length; k++) _legend(l, selected[k], k, i, units),
            ]),
            const SizedBox(height: 8),
            LayoutBuilder(
              builder: (context, c) => GestureDetector(
                onHorizontalDragUpdate: (d) => _scrubTo(l, d.localPosition.dx / c.maxWidth),
                onTapDown: (d) => _scrubTo(l, d.localPosition.dx / c.maxWidth),
                child: SizedBox(
                  height: 220,
                  width: double.infinity,
                  child: CustomPaint(
                    painter: LogChartPainter(
                      log: l,
                      keys: selected,
                      cursor: cursor,
                      units: units,
                    ),
                  ),
                ),
              ),
            ),
            Row(children: [
              Text(_dur(cursor - (l.rows == 0 ? 0 : l.time.first)),
                  style: const TextStyle(fontFamily: fontDigits, fontSize: 13, color: HaloColors.sub)),
              Expanded(
                child: Slider(
                  value: cursor.clamp(l.time.first, l.time.last),
                  min: l.time.first,
                  max: l.time.last <= l.time.first ? l.time.first + 1 : l.time.last,
                  onChanged: (v) => setState(() => cursor = v),
                ),
              ),
              Text(i < l.utc.length && l.utc[i].length >= 19 ? l.utc[i].substring(11, 19) : '',
                  style: const TextStyle(fontFamily: fontDigits, fontSize: 13, color: HaloColors.sub)),
            ]),
          ]),
        ),
      ),
      const SectionLabel('Channels'),
      Padding(
        padding: const EdgeInsets.symmetric(horizontal: 16),
        child: Wrap(spacing: 6, runSpacing: 6, children: [
          for (final c in [...l.channelColumns, if (l.columns['gps_kmh'] != null) l.columns['gps_kmh']!])
            FilterChip(
              label: Text(c.channel?.name ?? c.key),
              selected: selected.contains(c.key),
              selectedColor: HaloColors.accent.withValues(alpha: 0.22),
              showCheckmark: false,
              onSelected: (s) => setState(() {
                if (s) {
                  if (selected.length >= seriesColors.length) selected.removeAt(0);
                  selected.add(c.key);
                } else {
                  selected.remove(c.key);
                }
              }),
            ),
        ]),
      ),
      if (l.marks.isNotEmpty) ...[
        const SectionLabel('Marks'),
        for (var m = 0; m < l.marks.length; m++)
          ListTile(
            dense: true,
            leading: const Icon(Icons.bookmark, color: HaloColors.warn),
            title: Text('${l.markText[m]} at ${_dur(l.time[l.marks[m]] - l.time.first)}'),
            onTap: () => setState(() => cursor = l.time[l.marks[m]]),
          ),
      ],
    ]);
  }

  void _scrubTo(HaloLog l, double f) {
    final t = l.time.first + (l.time.last - l.time.first) * f.clamp(0.0, 1.0);
    setState(() => cursor = t);
  }

  Widget _legend(HaloLog l, String key, int k, int i, DisplayUnits units) {
    final col = l.columns[key];
    if (col == null) return const SizedBox();
    final v = col.values[i];
    final unit = key == 'gps_kmh' ? null : col.unit;
    final dv = v.isNaN ? null : (unit == null ? v : units.toDisplay(unit, v));
    final dec = col.channel == null ? 1 : units.decimals(col.channel!);
    final ul = unit == null ? (key == 'gps_kmh' ? 'km/h' : '') : units.label(unit);
    return Container(
      padding: const EdgeInsets.symmetric(horizontal: 10, vertical: 6),
      decoration: BoxDecoration(
        color: seriesColors[k % seriesColors.length].withValues(alpha: 0.12),
        borderRadius: BorderRadius.circular(10),
      ),
      child: Row(mainAxisSize: MainAxisSize.min, children: [
        Container(width: 10, height: 3, color: seriesColors[k % seriesColors.length]),
        const SizedBox(width: 6),
        Text(col.channel?.name ?? key, style: const TextStyle(fontSize: 12, color: HaloColors.sub)),
        const SizedBox(width: 6),
        Text(dv == null ? '--' : '${dv.toStringAsFixed(dec)} $ul',
            style: const TextStyle(fontSize: 13, fontWeight: FontWeight.w600)),
      ]),
    );
  }
}

String _dur(double s) {
  final m = s ~/ 60;
  final r = s - m * 60;
  return '$m:${r.toStringAsFixed(1).padLeft(4, '0')}';
}

/// Multi-channel line chart: every series is scaled to its own range so
/// boost, rpm and lambda can share one plot.
class LogChartPainter extends CustomPainter {
  final HaloLog log;
  final List<String> keys;
  final double cursor;
  final DisplayUnits units;
  LogChartPainter({required this.log, required this.keys, required this.cursor, required this.units});

  @override
  void paint(Canvas canvas, Size size) {
    if (log.rows < 2) return;
    final t0 = log.time.first, t1 = log.time.last;
    double xOf(double t) => (t - t0) / (t1 - t0) * size.width;
    final grid = Paint()
      ..color = HaloColors.outline
      ..strokeWidth = 1;
    for (var g = 0; g <= 4; g++) {
      final y = size.height * g / 4;
      canvas.drawLine(Offset(0, y), Offset(size.width, y), grid);
    }
    for (final m in log.marks) {
      final x = xOf(log.time[m]);
      canvas.drawLine(Offset(x, 0), Offset(x, size.height),
          Paint()
            ..color = HaloColors.warn.withValues(alpha: 0.5)
            ..strokeWidth = 1);
    }
    for (var k = 0; k < keys.length; k++) {
      final col = log.columns[keys[k]];
      if (col == null) continue;
      final r = col.range;
      if (r == null) continue;
      var (lo, hi) = r;
      if (hi - lo < 1e-9) {
        lo -= 1;
        hi += 1;
      }
      final pad = (hi - lo) * 0.08;
      lo -= pad;
      hi += pad;
      // Decimate to ~2 points per pixel (min/max per bucket).
      final path = Path();
      final buckets = (size.width * 2).clamp(1, log.rows).toInt();
      final per = log.rows / buckets;
      var started = false;
      for (var b = 0; b < buckets; b++) {
        final s = (b * per).floor(), e = ((b + 1) * per).floor().clamp(s + 1, log.rows);
        double mn = double.infinity, mx = double.negativeInfinity;
        for (var i = s; i < e; i++) {
          final v = col.values[i];
          if (v.isNaN) continue;
          if (v < mn) mn = v;
          if (v > mx) mx = v;
        }
        if (!mn.isFinite) {
          started = false;
          continue;
        }
        final x = xOf(log.time[s]);
        double y(double v) => size.height - (v - lo) / (hi - lo) * size.height;
        if (!started) {
          path.moveTo(x, y(mn));
          started = true;
        } else {
          path.lineTo(x, y(mn));
        }
        if (mx != mn) path.lineTo(x, y(mx));
      }
      canvas.drawPath(
          path,
          Paint()
            ..style = PaintingStyle.stroke
            ..strokeWidth = 1.8
            ..strokeJoin = StrokeJoin.round
            ..color = seriesColors[k % seriesColors.length]);
    }
    final cx = xOf(cursor.clamp(t0, t1));
    canvas.drawLine(Offset(cx, 0), Offset(cx, size.height),
        Paint()
          ..color = Colors.white
          ..strokeWidth = 1.5);
    canvas.drawCircle(Offset(cx, 0), 4, Paint()..color = Colors.white);
  }

  @override
  bool shouldRepaint(LogChartPainter old) =>
      old.cursor != cursor || old.keys != keys || old.log != log || old.units != units;
}

class _TrackMap extends StatefulWidget {
  final HaloLog log;
  final int index;
  final bool showTiles;
  const _TrackMap({required this.log, required this.index, required this.showTiles});
  @override
  State<_TrackMap> createState() => _TrackMapState();
}

class _TrackMapState extends State<_TrackMap> {
  late final List<LatLng> pts = _points();

  List<LatLng> _points() {
    final la = widget.log.lat!.values, lo = widget.log.lon!.values;
    return [
      for (var i = 0; i < widget.log.rows; i++)
        if (!la[i].isNaN && !lo[i].isNaN) LatLng(la[i], lo[i]),
    ];
  }

  @override
  Widget build(BuildContext context) {
    final la = widget.log.lat!.values[widget.index], lo = widget.log.lon!.values[widget.index];
    final here = la.isNaN || lo.isNaN ? null : LatLng(la, lo);
    return Stack(children: [
      FlutterMap(
        options: MapOptions(
          initialCameraFit: CameraFit.bounds(bounds: LatLngBounds.fromPoints(pts), padding: const EdgeInsets.all(28)),
          backgroundColor: const Color(0xFF0B0D10),
          interactionOptions: const InteractionOptions(flags: InteractiveFlag.all & ~InteractiveFlag.rotate),
        ),
        children: [
          if (widget.showTiles)
            TileLayer(
              urlTemplate: 'https://tile.openstreetmap.org/{z}/{x}/{y}.png',
              userAgentPackageName: 'com.halo.gauge',
              tileBuilder: _darkTiles,
            ),
          PolylineLayer(polylines: [
            Polyline(points: pts, strokeWidth: 4, color: HaloColors.accent),
          ]),
          if (here != null)
            MarkerLayer(markers: [
              Marker(
                point: here,
                width: 18,
                height: 18,
                child: Container(
                  decoration: BoxDecoration(
                    shape: BoxShape.circle,
                    color: Colors.white,
                    border: Border.all(color: HaloColors.accent, width: 4),
                  ),
                ),
              ),
            ]),
        ],
      ),
      if (widget.showTiles)
        Positioned(
          right: 6,
          bottom: 4,
          child: Container(
            padding: const EdgeInsets.symmetric(horizontal: 6, vertical: 2),
            color: Colors.black54,
            child: const Text('© OpenStreetMap contributors', style: TextStyle(fontSize: 10, color: HaloColors.sub)),
          ),
        ),
    ]);
  }

  // Inverted, desaturated OSM tiles so the map suits the dark UI.
  static Widget _darkTiles(BuildContext context, Widget tile, TileImage image) => ColorFiltered(
        colorFilter: const ColorFilter.matrix([
          -0.25, -0.5, -0.1, 0, 255 * 0.85, //
          -0.25, -0.5, -0.1, 0, 255 * 0.87,
          -0.25, -0.5, -0.1, 0, 255 * 0.92,
          0, 0, 0, 1, 0,
        ]),
        child: tile,
      );
}
