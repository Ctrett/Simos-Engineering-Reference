import 'dart:typed_data';

import '../gen/channels_gen.dart';
import 'units.dart';

/// One column of a halo-log.
class LogColumn {
  final String header; // as written, e.g. "boost[kpa]"
  final String key; // "boost"
  final String? unitTag; // "kpa"
  final Float64List values;
  LogColumn(this.header, this.key, this.unitTag, this.values);

  ChannelInfo? get channel => Channels.byKey[key];

  Unit? get unit => channel?.unit ?? (unitTag == null ? null : unitFromTag(unitTag!));

  /// min/max ignoring NaN; null if no finite values.
  (double, double)? get range {
    double lo = double.infinity, hi = double.negativeInfinity;
    for (final v in values) {
      if (v.isNaN) continue;
      if (v < lo) lo = v;
      if (v > hi) hi = v;
    }
    return lo.isFinite ? (lo, hi) : null;
  }
}

/// Parsed halo-log v1 CSV (protocol.md section 3).
///
/// ```
/// # halo-log v1 car=simos18 device=3A41F2 fw=0.3.0
/// time_s,utc,lat,lon,gps_kmh,...,<channel key>[unit],...,mark
/// ```
class HaloLog {
  static const fixedColumns = ['time_s', 'utc', 'lat', 'lon', 'gps_kmh'];

  final int version;
  final Map<String, String> meta;
  final List<String> headers;
  final Float64List time;
  final List<String> utc;
  final Map<String, LogColumn> columns; // numeric columns by key (incl. lat/lon/gps_kmh)
  final List<int> marks; // row indices with a non-empty mark
  final List<String> markText;

  HaloLog({
    required this.version,
    required this.meta,
    required this.headers,
    required this.time,
    required this.utc,
    required this.columns,
    required this.marks,
    required this.markText,
  });

  int get rows => time.length;
  double get duration => rows == 0 ? 0 : time.last - time.first;

  LogColumn? get lat => columns['lat'];
  LogColumn? get lon => columns['lon'];

  bool get hasTrack {
    final la = lat, lo = lon;
    if (la == null || lo == null) return false;
    for (var i = 0; i < rows; i++) {
      if (!la.values[i].isNaN && !lo.values[i].isNaN && (la.values[i] != 0 || lo.values[i] != 0)) {
        return true;
      }
    }
    return false;
  }

  /// Channel columns (everything but the fixed ones and mark).
  List<LogColumn> get channelColumns => columns.values
      .where((c) => !fixedColumns.contains(c.key))
      .toList();

  /// Row index nearest to time [t].
  int indexAt(double t) {
    if (rows == 0) return 0;
    var lo = 0, hi = rows - 1;
    while (lo < hi) {
      final mid = (lo + hi) >> 1;
      if (time[mid] < t) {
        lo = mid + 1;
      } else {
        hi = mid;
      }
    }
    if (lo > 0 && (t - time[lo - 1]).abs() < (time[lo] - t).abs()) return lo - 1;
    return lo;
  }

  static (String, String?) splitHeader(String h) {
    final m = RegExp(r'^([^\[]+)\[([^\]]*)\]$').firstMatch(h.trim());
    if (m == null) return (h.trim(), null);
    return (m.group(1)!.trim(), m.group(2)!.trim());
  }

  static HaloLog parse(String text) {
    final lines = text.split(RegExp(r'\r?\n'));
    var li = 0;
    var version = 0;
    final meta = <String, String>{};
    // Leading comment lines.
    while (li < lines.length && lines[li].startsWith('#')) {
      final l = lines[li].substring(1).trim();
      final parts = l.split(RegExp(r'\s+'));
      if (parts.length >= 2 && parts[0] == 'halo-log') {
        version = int.tryParse(parts[1].replaceFirst('v', '')) ?? 0;
        for (final p in parts.skip(2)) {
          final eq = p.indexOf('=');
          if (eq > 0) meta[p.substring(0, eq)] = p.substring(eq + 1);
        }
      }
      li++;
    }
    if (li >= lines.length) throw const FormatException('no header line');
    final headers = lines[li++].split(',').map((e) => e.trim()).toList();
    final timeIdx = headers.indexOf('time_s');
    final utcIdx = headers.indexOf('utc');
    final markIdx = headers.indexOf('mark');

    final rowsRaw = <List<String>>[];
    for (; li < lines.length; li++) {
      final l = lines[li];
      if (l.trim().isEmpty || l.startsWith('#')) continue;
      rowsRaw.add(l.split(','));
    }
    final n = rowsRaw.length;
    final time = Float64List(n);
    final utc = List<String>.filled(n, '');
    final numeric = <int, LogColumn>{};
    for (var c = 0; c < headers.length; c++) {
      if (c == utcIdx || c == markIdx || c == timeIdx) continue;
      final (key, unit) = splitHeader(headers[c]);
      numeric[c] = LogColumn(headers[c], key, unit, Float64List(n));
    }
    final marks = <int>[];
    final markText = <String>[];
    for (var r = 0; r < n; r++) {
      final row = rowsRaw[r];
      String cell(int c) => c >= 0 && c < row.length ? row[c].trim() : '';
      time[r] = double.tryParse(cell(timeIdx)) ?? (r == 0 ? 0 : time[r - 1]);
      if (utcIdx >= 0) utc[r] = cell(utcIdx);
      numeric.forEach((c, col) {
        final s = cell(c);
        col.values[r] = s.isEmpty ? double.nan : (double.tryParse(s) ?? double.nan);
      });
      if (markIdx >= 0 && cell(markIdx).isNotEmpty) {
        marks.add(r);
        markText.add(cell(markIdx));
      }
    }
    return HaloLog(
      version: version,
      meta: meta,
      headers: headers,
      time: time,
      utc: utc,
      columns: {for (final c in numeric.values) c.key: c},
      marks: marks,
      markText: markText,
    );
  }
}

/// Writes a halo-log v1 CSV. Used by the demo device and tests.
class HaloLogWriter {
  final StringBuffer _b = StringBuffer();
  final List<ChannelInfo> channels;

  HaloLogWriter(
      {required this.channels,
      String car = 'simos18',
      String device = '000000',
      String fw = '0.0.0'}) {
    _b.writeln('# halo-log v1 car=$car device=$device fw=$fw');
    _b.writeln([
      ...HaloLog.fixedColumns,
      for (final c in channels) '${c.key}[${baseUnitTag(c.unit)}]',
      'mark',
    ].join(','));
  }

  static String _f(double v, int dec) => v.isNaN ? '' : v.toStringAsFixed(dec);

  void row({
    required double t,
    required String utc,
    double lat = double.nan,
    double lon = double.nan,
    double gpsKmh = double.nan,
    required Map<String, double> values,
    String mark = '',
  }) {
    _b.writeln([
      t.toStringAsFixed(3),
      utc,
      _f(lat, 6),
      _f(lon, 6),
      _f(gpsKmh, 1),
      for (final c in channels) _f(values[c.key] ?? double.nan, c.unit == Unit.lambda || c.unit == Unit.g ? 3 : 2),
      mark,
    ].join(','));
  }

  @override
  String toString() => _b.toString();
}
