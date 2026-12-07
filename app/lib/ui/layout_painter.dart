import 'dart:math' as math;

import 'package:material_ui/material_ui.dart';

import '../gen/channels_gen.dart';
import '../protocol/alerts.dart';
import '../protocol/layout.dart';
import '../protocol/units.dart';
import '../state/live_data.dart';
import 'theme.dart';

/// Alert limits (base units) per channel key, from the `alerts` setting.
typedef AlertLimits = Map<String, AlertLimit>;

/// Resolved numbers for one widget's channel, in display units.
class _Ch {
  final ChannelInfo? info;
  final double? value;
  final double min, max;
  final double? warn, crit;
  _Ch(this.info, this.value, this.min, this.max, this.warn, this.crit);

  double frac(double v) => max == min ? 0 : ((v - min) / (max - min)).clamp(0.0, 1.0);

  /// 0 normal, 1 warn, 2 crit.
  bool get below => AlertLimit(warn: warn, crit: crit).below;
  int level(double v) => AlertLimit(warn: warn, crit: crit).level(v);
}

/// Draws a layout (spec/layout.md) on the 466 x 466 canvas, scaled to the
/// paint size. Used by the editor, the gauge list thumbnails and the
/// screenshots, so the preview follows exactly one set of rules.
class LayoutPainter extends CustomPainter {
  final Layout layout;
  final LiveData live;
  final DisplayUnits units;
  final AlertLimits alerts;
  final int? selected;
  final bool showBezel;

  LayoutPainter({
    required this.layout,
    required this.live,
    required this.units,
    this.alerts = const {},
    this.selected,
    this.showBezel = true,
  }) : super(repaint: live);

  static const _c = Offset(Layout.centre, Layout.centre);

  @override
  void paint(Canvas canvas, Size size) {
    final s = size.shortestSide / Layout.canvas;
    canvas.save();
    canvas.translate((size.width - Layout.canvas * s) / 2, (size.height - Layout.canvas * s) / 2);
    canvas.scale(s);
    final round = Path()..addOval(Rect.fromCircle(center: _c, radius: Layout.centre));
    canvas.save();
    canvas.clipPath(round);
    canvas.drawRect(const Rect.fromLTWH(0, 0, Layout.canvas, Layout.canvas),
        Paint()..color = HaloColors.parse(layout.bg, Colors.black));
    for (var i = 0; i < layout.widgets.length; i++) {
      final w = layout.widgets[i];
      try {
        _draw(canvas, w);
      } catch (_) {
        // A broken widget must not take the whole preview down.
      }
    }
    if (selected != null && selected! < layout.widgets.length) {
      final r = boundsOf(layout.widgets[selected!], units);
      if (r != null) {
        final p = Paint()
          ..color = HaloColors.accent
          ..style = PaintingStyle.stroke
          ..strokeWidth = 2 / s;
        canvas.drawRRect(RRect.fromRectAndRadius(r.inflate(4), const Radius.circular(6)), p);
      }
    }
    canvas.restore();
    if (showBezel) {
      canvas.drawCircle(
          _c,
          Layout.centre + 1.5 / s,
          Paint()
            ..style = PaintingStyle.stroke
            ..strokeWidth = 3 / s
            ..color = const Color(0xFF30353D));
    }
    canvas.restore();
  }

  // ------------------------------------------------------------ helpers

  _Ch _resolve(LayoutWidget w, String? key) {
    final info = key == null ? null : Channels.byKey[key];
    final base = key == null ? null : live.valueByKey(key);
    final u = info?.unit;
    double disp(double v) => u == null ? v : units.toDisplay(u, v);
    final value = base == null ? null : disp(base);
    final min = w.min ?? (info?.min != null ? disp(info!.min!) : 0);
    final max = w.max ?? (info?.max != null ? disp(info!.max!) : 100);
    final a = key == null ? null : alerts[key];
    final warn = w.warn ?? (a?.warn != null ? disp(a!.warn!) : null);
    final crit = w.crit ?? (a?.crit != null ? disp(a!.crit!) : null);
    return _Ch(info, value, min, max, warn, crit);
  }

  static Color _levelColor(int lvl, Color normal) =>
      lvl == 2 ? HaloColors.crit : (lvl == 1 ? HaloColors.warn : normal);

  static TextPainter textPainter(String text, String font, Color color, {bool digits = false}) {
    final size = fontSizes[font] ?? 18;
    final isDigit = digits && (font == 'l' || font == 'xl' || font == 'xxl');
    return TextPainter(
      text: TextSpan(
        text: text,
        style: TextStyle(
          fontFamily: isDigit ? fontDigits : fontUi,
          fontSize: size,
          height: 1.0,
          color: color,
          fontWeight: isDigit ? FontWeight.w700 : FontWeight.w500,
          letterSpacing: isDigit ? -0.5 : (size <= 18 ? 1.0 : 0),
          fontFeatures: const [FontFeature.tabularFigures()],
        ),
      ),
      textDirection: TextDirection.ltr,
    )..layout();
  }

  /// Top-left of a text anchored at (x, y) = baseline point per `align`.
  static Offset textOrigin(TextPainter tp, double x, double y, String align) {
    final base = tp.computeDistanceToActualBaseline(TextBaseline.alphabetic);
    final dx = switch (align) { 'l' => 0.0, 'r' => tp.width, _ => tp.width / 2 };
    return Offset(x - dx, y - base);
  }

  void _text(Canvas c, String s, LayoutWidget w, Color color, {bool digits = false}) {
    final tp = textPainter(s, w.font, color, digits: digits);
    tp.paint(c, textOrigin(tp, w.x ?? Layout.centre, w.y ?? Layout.centre, w.align));
  }

  static String _fmt(double? v, int dec) => v == null ? '--' : v.toStringAsFixed(dec);

  int _dec(LayoutWidget w, ChannelInfo? info) =>
      w.dec ?? (info == null ? 0 : units.decimals(info));

  // ------------------------------------------------------------ widgets

  void _draw(Canvas c, LayoutWidget w) {
    switch (w.type) {
      case 'arc':
        _arc(c, w);
      case 'value':
        final ch = _resolve(w, w.ch);
        final col = ch.value == null
            ? HaloColors.parse(w.color)
            : _levelColor(ch.level(ch.value!), HaloColors.parse(w.color));
        _text(c, _fmt(ch.value, _dec(w, ch.info)), w, col, digits: true);
      case 'unit':
        final info = w.ch == null ? null : Channels.byKey[w.ch!];
        _text(c, info == null ? '' : units.label(info.unit), w, HaloColors.parse(w.color, HaloColors.sub));
      case 'label':
        _text(c, w.text, w, HaloColors.parse(w.color));
      case 'peak':
        final ch = _resolve(w, w.ch);
        final p = w.ch == null ? null : live.peakByKey(w.ch!);
        final dp = p == null || ch.info == null ? null : units.toDisplay(ch.info!.unit, p);
        _text(c, _fmt(dp, _dec(w, ch.info)), w, HaloColors.parse(w.color, HaloColors.warn), digits: true);
      case 'gear':
        final g = live.valueByKey(w.ch ?? 'gear');
        final s = g == null ? '-' : (g.round() == 0 ? 'N' : '${g.round()}');
        _text(c, s, w, HaloColors.parse(w.color), digits: true);
      case 'bar':
        _bar(c, w);
      case 'bars':
        _bars(c, w);
      case 'graph':
        _graph(c, w);
      case 'shift':
        _shift(c, w);
      case 'app':
        _app(c, w);
      default:
        break; // unknown types are skipped (layout.md)
    }
  }

  double _angle(LayoutWidget w, double frac) => (w.start + w.sweep * frac) * math.pi / 180;

  void _arc(Canvas c, LayoutWidget w) {
    final ch = _resolve(w, w.ch);
    final r = w.r ?? 222;
    final sw = w.w ?? 14;
    final rect = Rect.fromCircle(center: _c, radius: r);
    final startRad = w.start * math.pi / 180;
    final sweepRad = w.sweep * math.pi / 180;
    final color = HaloColors.parse(w.color, HaloColors.accent);
    final stroke = Paint()
      ..style = PaintingStyle.stroke
      ..strokeWidth = sw
      ..strokeCap = StrokeCap.butt;

    // Track.
    c.drawArc(rect, startRad, sweepRad, false, stroke..color = HaloColors.dim);
    // Warn zone hint on the track.
    if (ch.warn != null && !ch.below) {
      final f = ch.frac(ch.warn!);
      c.drawArc(rect, _angle(w, f), sweepRad * (1 - f), false,
          stroke..color = HaloColors.crit.withValues(alpha: 0.22));
    }
    // Fill: min -> value, red past warn.
    if (ch.value != null) {
      final fv = ch.frac(ch.value!);
      final fw = ch.warn == null || ch.below ? 1.0 : ch.frac(ch.warn!);
      final f1 = math.min(fv, fw);
      final fillCol = ch.below ? _levelColor(ch.level(ch.value!), color) : color;
      if (f1 > 0) c.drawArc(rect, startRad, sweepRad * f1, false, stroke..color = fillCol);
      if (fv > fw) {
        c.drawArc(rect, _angle(w, fw), sweepRad * (fv - fw), false, stroke..color = HaloColors.crit);
      }
    }
    // Ticks and labels.
    final inner = r - sw / 2;
    var step = w.ticks;
    if ((step == null || step <= 0) && w.labels) step = _niceStep(ch.max - ch.min);
    if (step != null && step > 0 && (ch.max - ch.min) / step <= 60) {
      final tick = Paint()
        ..color = HaloColors.sub
        ..strokeWidth = 2;
      final first = (ch.min / step).ceil() * step;
      final divisor = step >= 1000 ? 1000.0 : 1.0;
      for (var v = first; v <= ch.max + step * 1e-6; v += step) {
        final a = _angle(w, ch.frac(v));
        final dir = Offset(math.cos(a), math.sin(a));
        c.drawLine(_c + dir * (inner - 2), _c + dir * (inner - 12), tick);
        if (w.labels) {
          final lv = v / divisor;
          final dec = (lv - lv.roundToDouble()).abs() < 1e-6 ? 0 : (step < 0.1 ? 2 : 1);
          final tp = textPainter(lv.toStringAsFixed(dec), 's', HaloColors.sub);
          final p = _c + dir * (inner - 26);
          tp.paint(c, p - Offset(tp.width / 2, tp.height / 2));
        }
      }
    }
    // Marker (second channel).
    if (w.marker != null) {
      final m = _resolve(w, w.marker);
      if (m.value != null) {
        final a = _angle(w, ch.frac(m.value!));
        final dir = Offset(math.cos(a), math.sin(a));
        c.drawLine(_c + dir * (r - sw / 2 - 4), _c + dir * (r + sw / 2 + 3),
            Paint()
              ..color = HaloColors.text
              ..strokeWidth = 3
              ..strokeCap = StrokeCap.round);
      }
    }
    // Peak.
    if (w.peak && w.ch != null && ch.info != null) {
      final p = live.peakByKey(w.ch!);
      if (p != null) {
        final a = _angle(w, ch.frac(units.toDisplay(ch.info!.unit, p)));
        final dir = Offset(math.cos(a), math.sin(a));
        final nrm = Offset(-dir.dy, dir.dx);
        final tip = _c + dir * (r - sw / 2 - 3);
        final path = Path()
          ..moveTo(tip.dx, tip.dy)
          ..lineTo((tip - dir * 9 + nrm * 5).dx, (tip - dir * 9 + nrm * 5).dy)
          ..lineTo((tip - dir * 9 - nrm * 5).dx, (tip - dir * 9 - nrm * 5).dy)
          ..close();
        c.drawPath(path, Paint()..color = HaloColors.warn);
      }
    }
  }

  static double _niceStep(double range) {
    if (range <= 0) return 1;
    final raw = range / 6;
    final mag = math.pow(10, (math.log(raw) / math.ln10).floor()).toDouble();
    for (final m in [1.0, 2.0, 2.5, 5.0, 10.0]) {
      if (m * mag >= raw) return m * mag;
    }
    return 10 * mag;
  }

  void _bar(Canvas c, LayoutWidget w) {
    final ch = _resolve(w, w.ch);
    final rect = Rect.fromLTWH(w.x ?? 133, w.y ?? 300, w.w ?? 200, w.h ?? 10);
    final rad = Radius.circular(math.min(rect.width, rect.height) / 2);
    c.drawRRect(RRect.fromRectAndRadius(rect, rad), Paint()..color = HaloColors.dim);
    if (ch.value == null) return;
    final f = ch.frac(ch.value!);
    final col = _levelColor(ch.level(ch.value!), HaloColors.parse(w.color, HaloColors.accent));
    final fill = w.vertical
        ? Rect.fromLTRB(rect.left, rect.bottom - rect.height * f, rect.right, rect.bottom)
        : Rect.fromLTWH(rect.left, rect.top, rect.width * f, rect.height);
    c.drawRRect(RRect.fromRectAndRadius(fill, rad), Paint()..color = col);
  }

  void _bars(Canvas c, LayoutWidget w) {
    final bw = w.w ?? 44, bh = w.h ?? 80, gap = w.gap;
    final x0 = w.x ?? 118, y0 = w.y ?? 290;
    final chs = w.chs;
    for (var i = 0; i < chs.length; i++) {
      final ch = _resolve(w, chs[i]);
      final rect = Rect.fromLTWH(x0 + i * (bw + gap), y0, bw, bh);
      const rad = Radius.circular(6);
      c.drawRRect(RRect.fromRectAndRadius(rect, rad), Paint()..color = HaloColors.dim);
      // bars show magnitude (knock pull is negative), same as the gauge firmware
      final mag = ch.value?.abs();
      if (mag != null) {
        final f = ch.frac(mag);
        final col = _levelColor(ch.level(mag), HaloColors.parse(w.color, HaloColors.accent));
        c.drawRRect(
            RRect.fromRectAndRadius(
                Rect.fromLTRB(rect.left, rect.bottom - bh * f, rect.right, rect.bottom), rad),
            Paint()..color = col);
      }
      final vt = textPainter(_fmt(mag, w.dec ?? 1), 's', HaloColors.text);
      vt.paint(c, textOrigin(vt, rect.center.dx, rect.bottom + 18, 'c'));
      final it = textPainter('${i + 1}', 's', HaloColors.sub);
      it.paint(c, textOrigin(it, rect.center.dx, rect.bottom + 36, 'c'));
    }
  }

  void _graph(Canvas c, LayoutWidget w) {
    final ch = _resolve(w, w.ch);
    final rect = Rect.fromLTWH(w.x ?? 133, w.y ?? 330, w.w ?? 200, w.h ?? 40);
    c.drawLine(rect.bottomLeft, rect.bottomRight, Paint()
      ..color = HaloColors.dim
      ..strokeWidth = 1);
    if (ch.info == null) return;
    final hist = live.history(ch.info!.id, w.seconds).toList();
    if (hist.length < 2) return;
    final tEnd = live.now, secs = w.seconds;
    final path = Path();
    var started = false;
    for (final s in hist) {
      if (s.v.isNaN) {
        started = false;
        continue;
      }
      final dv = units.toDisplay(ch.info!.unit, s.v);
      final x = rect.right - (tEnd - s.t) / secs * rect.width;
      final y = rect.bottom - ch.frac(dv) * rect.height;
      if (!started) {
        path.moveTo(x, y);
        started = true;
      } else {
        path.lineTo(x, y);
      }
    }
    c.save();
    c.clipRect(rect.inflate(2));
    c.drawPath(
        path,
        Paint()
          ..style = PaintingStyle.stroke
          ..strokeWidth = 2.5
          ..strokeJoin = StrokeJoin.round
          ..color = HaloColors.parse(w.color, HaloColors.accent));
    c.restore();
  }

  void _shift(Canvas c, LayoutWidget w) {
    final lvl = live.shiftLevel;
    if (lvl <= 0) return;
    if (lvl >= 4 && (live.now * 10).floor().isOdd) return; // flash
    final col = switch (lvl) { 1 => HaloColors.ok, 2 => HaloColors.warn, _ => HaloColors.crit };
    c.drawCircle(
        _c,
        w.r ?? 230,
        Paint()
          ..style = PaintingStyle.stroke
          ..strokeWidth = 6
          ..color = col);
  }

  void _app(Canvas c, LayoutWidget w) {
    final name = switch (w.app) {
      'gmeter' => 'G-METER',
      'perf' => 'PERF TIMER',
      'lap' => 'LAP TIMER',
      'status' => 'STATUS',
      final s => s.toUpperCase(),
    };
    final ring = Paint()
      ..style = PaintingStyle.stroke
      ..strokeWidth = 2
      ..color = HaloColors.dim;
    c.drawCircle(_c, 150, ring);
    c.drawCircle(_c, 75, ring);
    c.drawLine(const Offset(83, 233), const Offset(383, 233), ring);
    c.drawLine(const Offset(233, 83), const Offset(233, 383), ring);
    final tp = textPainter(name, 'm', HaloColors.accent);
    tp.paint(c, textOrigin(tp, 233, 200, 'c'));
    final sub = textPainter('built-in app', 's', HaloColors.sub);
    sub.paint(c, textOrigin(sub, 233, 280, 'c'));
  }

  // ------------------------------------------------------------ hit testing

  /// Approximate bounds of a widget on the 466 canvas (editor selection).
  static Rect? boundsOf(LayoutWidget w, DisplayUnits units) {
    switch (w.type) {
      case 'arc':
      case 'shift':
        final r = (w.r ?? 222) + (w.w ?? 6) / 2;
        return Rect.fromCircle(center: _c, radius: r);
      case 'app':
        return Rect.fromCircle(center: _c, radius: 150);
      case 'bar':
      case 'graph':
        return Rect.fromLTWH(w.x ?? 133, w.y ?? 300, w.w ?? 200, w.h ?? 10);
      case 'bars':
        final n = w.chs.length;
        final bw = w.w ?? 44, gap = w.gap;
        return Rect.fromLTWH(w.x ?? 118, w.y ?? 290, n * bw + (n - 1) * gap, (w.h ?? 80) + 40);
      default:
        final sample = switch (w.type) {
          'label' => w.text,
          'unit' => w.ch == null || Channels.byKey[w.ch!] == null ? 'unit' : units.label(Channels.byKey[w.ch!]!.unit),
          'gear' => '4',
          _ => '88.8',
        };
        final tp = textPainter(sample.isEmpty ? ' ' : sample, w.font, Colors.white,
            digits: w.type != 'label' && w.type != 'unit');
        final o = textOrigin(tp, w.x ?? 233, w.y ?? 233, w.align);
        return o & Size(tp.width, tp.height);
    }
  }

  /// Topmost widget at canvas point [p] (466 space), preferring small ones
  /// over full-ring widgets.
  static int? hitWidget(Layout l, Offset p, DisplayUnits units) {
    int? ring;
    for (var i = l.widgets.length - 1; i >= 0; i--) {
      final w = l.widgets[i];
      final b = boundsOf(w, units);
      if (b == null) continue;
      if (w.type == 'arc' || w.type == 'shift' || w.type == 'app') {
        final d = (p - _c).distance;
        final r = w.type == 'app' ? 150.0 : (w.r ?? 222);
        final tol = w.type == 'app' ? 150.0 : math.max(14.0, (w.w ?? 6));
        if ((d - r).abs() <= tol) ring ??= i;
        continue;
      }
      if (b.inflate(8).contains(p)) return i;
    }
    return ring;
  }

  @override
  bool shouldRepaint(LayoutPainter old) =>
      old.layout != layout || old.selected != selected || old.units != units || old.alerts != alerts;
}

/// Round gauge preview widget.
class GaugePreview extends StatelessWidget {
  final Layout layout;
  final LiveData live;
  final DisplayUnits units;
  final AlertLimits alerts;
  final int? selected;
  final int revision; // bump to force repaint after edits
  const GaugePreview({
    super.key,
    required this.layout,
    required this.live,
    required this.units,
    this.alerts = const {},
    this.selected,
    this.revision = 0,
  });

  @override
  Widget build(BuildContext context) => AspectRatio(
        aspectRatio: 1,
        child: RepaintBoundary(
          child: CustomPaint(
            painter: _RevPainter(
              LayoutPainter(layout: layout, live: live, units: units, alerts: alerts, selected: selected),
              revision,
            ),
          ),
        ),
      );
}

class _RevPainter extends CustomPainter {
  final LayoutPainter inner;
  final int revision;
  _RevPainter(this.inner, this.revision) : super(repaint: inner.live);
  @override
  void paint(Canvas canvas, Size size) => inner.paint(canvas, size);
  @override
  bool shouldRepaint(_RevPainter old) => old.revision != revision || inner.shouldRepaint(old.inner);
}
