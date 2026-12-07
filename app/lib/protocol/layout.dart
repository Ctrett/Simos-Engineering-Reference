import 'dart:convert';

/// Layout format v1 (spec/layout.md). The model keeps the raw JSON map of
/// every widget so unknown fields and unknown widget types survive a
/// load -> edit -> save round trip.
class Layout {
  static const canvas = 466.0;
  static const centre = 233.0;
  static const maxWidgets = 32;
  static const maxScreensPerGauge = 12;
  static const maxFileBytes = 8 * 1024;

  final Map<String, dynamic> _extra; // unknown top-level fields
  int v;
  String name;
  String bg;
  final List<LayoutWidget> widgets;

  Layout({
    this.v = 1,
    required this.name,
    this.bg = '#000000',
    List<LayoutWidget>? widgets,
    Map<String, dynamic>? extra,
  })  : widgets = widgets ?? [],
        _extra = extra ?? {};

  factory Layout.fromJson(Map<String, dynamic> j) {
    final extra = Map<String, dynamic>.from(j)
      ..remove('v')
      ..remove('name')
      ..remove('bg')
      ..remove('widgets');
    return Layout(
      v: (j['v'] as num?)?.toInt() ?? 1,
      name: j['name']?.toString() ?? 'Untitled',
      bg: j['bg']?.toString() ?? '#000000',
      widgets: [
        for (final w in (j['widgets'] as List? ?? const []))
          LayoutWidget(Map<String, dynamic>.from(w as Map)),
      ],
      extra: extra,
    );
  }

  factory Layout.parse(String json) =>
      Layout.fromJson(Map<String, dynamic>.from(jsonDecode(json) as Map));

  Map<String, dynamic> toJson() => {
        'v': v,
        'name': name,
        'bg': bg,
        ..._extra,
        'widgets': [for (final w in widgets) w.toJson()],
      };

  /// Pretty JSON (1-space indent, matching spec/layouts).
  String encode({bool pretty = true}) => pretty
      ? const JsonEncoder.withIndent(' ').convert(toJson())
      : jsonEncode(toJson());

  Layout copy() => Layout.fromJson(jsonDecode(jsonEncode(toJson())) as Map<String, dynamic>);

  /// File name on the gauge: `/cfg/screens/<name>.json`.
  String get fileStem => slug(name);

  static String slug(String s) {
    final t = s.toLowerCase().replaceAll(RegExp(r'[^a-z0-9]+'), '_').replaceAll(RegExp(r'^_+|_+$'), '');
    return t.isEmpty ? 'screen' : t;
  }

  String get devicePath => '/cfg/screens/$fileStem.json';

  /// Channel keys this layout needs (for subscriptions).
  Set<String> get channelKeys {
    final out = <String>{};
    for (final w in widgets) {
      if (w.ch != null) out.add(w.ch!);
      if (w.marker != null) out.add(w.marker!);
      out.addAll(w.chs);
      if (w.type == 'gear') out.add('gear');
      if (w.type == 'shift') out.add('rpm');
    }
    return out;
  }

  /// Validation against the limits in layout.md. Returns problems (empty = ok).
  List<String> validate() {
    final p = <String>[];
    if (widgets.length > maxWidgets) p.add('More than $maxWidgets widgets');
    final apps = widgets.where((w) => w.type == 'app').length;
    if (apps > 0 && widgets.length > 1) p.add('An app widget must be the only widget');
    final bytes = utf8.encode(encode(pretty: false)).length;
    if (bytes > maxFileBytes) p.add('File is $bytes bytes (max $maxFileBytes)');
    return p;
  }
}

/// Known widget types (layout.md). Others are kept but drawn as nothing.
const widgetTypes = [
  'arc', 'value', 'unit', 'label', 'bar', 'bars', 'graph', 'gear', 'shift', 'peak', 'app'
];

const appNames = ['gmeter', 'perf', 'lap', 'status'];

const fontSizes = {'s': 14.0, 'm': 18.0, 'l': 42.0, 'xl': 78.0, 'xxl': 92.0};

const themeColorNames = ['text', 'sub', 'dim', 'accent', 'ok', 'warn', 'crit'];

class LayoutWidget {
  final Map<String, dynamic> raw;
  LayoutWidget(this.raw);

  factory LayoutWidget.create(String type) => LayoutWidget(defaultsFor(type));

  Map<String, dynamic> toJson() => Map<String, dynamic>.from(raw);

  LayoutWidget copy() => LayoutWidget(jsonDecode(jsonEncode(raw)) as Map<String, dynamic>);

  String get type => raw['type']?.toString() ?? '';
  bool get known => widgetTypes.contains(type);

  double? _d(String k) => (raw[k] as num?)?.toDouble();
  void _set(String k, Object? v) => v == null ? raw.remove(k) : raw[k] = v;

  String? get ch => raw['ch']?.toString();
  set ch(String? v) => _set('ch', v);
  List<String> get chs =>
      (raw['chs'] as List?)?.map((e) => e.toString()).toList() ?? const [];
  set chs(List<String> v) => _set('chs', v);

  double? get x => _d('x');
  set x(double? v) => _set('x', v == null ? null : _num(v));
  double? get y => _d('y');
  set y(double? v) => _set('y', v == null ? null : _num(v));
  double? get w => _d('w');
  set w(double? v) => _set('w', v == null ? null : _num(v));
  double? get h => _d('h');
  set h(double? v) => _set('h', v == null ? null : _num(v));
  double? get r => _d('r');
  set r(double? v) => _set('r', v == null ? null : _num(v));

  double? get min => _d('min');
  set min(double? v) => _set('min', v == null ? null : _num(v));
  double? get max => _d('max');
  set max(double? v) => _set('max', v == null ? null : _num(v));
  double? get warn => _d('warn');
  set warn(double? v) => _set('warn', v == null ? null : _num(v));
  double? get crit => _d('crit');
  set crit(double? v) => _set('crit', v == null ? null : _num(v));

  double get start => _d('start') ?? 135;
  double get sweep => _d('sweep') ?? 270;
  double? get ticks => _d('ticks');
  bool get labels => raw['labels'] == true;
  String? get marker => raw['marker']?.toString();
  bool get peak => raw['peak'] == true;
  bool get vertical => raw['vertical'] == true;
  double get gap => _d('gap') ?? 8;
  double get seconds => _d('seconds') ?? 10;
  int? get dec => (raw['dec'] as num?)?.toInt();
  String get font => raw['font']?.toString() ?? 'm';
  set font(String v) => raw['font'] = v;
  String get align => raw['align']?.toString() ?? 'c';
  String? get color => raw['color']?.toString();
  set color(String? v) => _set('color', v);
  String get text => raw['text']?.toString() ?? '';
  set text(String v) => raw['text'] = v;
  String get app => raw['app']?.toString() ?? '';

  /// Whether the widget is positioned by x/y (vs. centred ring widgets).
  bool get hasXY => !(type == 'arc' || type == 'shift' || type == 'app');

  static Object _num(double v) => v == v.roundToDouble() ? v.round() : double.parse(v.toStringAsFixed(2));

  static Map<String, dynamic> defaultsFor(String type) {
    switch (type) {
      case 'arc':
        return {'type': 'arc', 'ch': 'rpm', 'r': 222, 'w': 14, 'start': 135, 'sweep': 270, 'color': 'accent', 'labels': true};
      case 'value':
        return {'type': 'value', 'ch': 'rpm', 'x': 233, 'y': 260, 'font': 'l', 'dec': 0};
      case 'unit':
        return {'type': 'unit', 'ch': 'rpm', 'x': 233, 'y': 300, 'font': 'm', 'color': 'sub'};
      case 'label':
        return {'type': 'label', 'text': 'LABEL', 'x': 233, 'y': 150, 'font': 'm', 'color': 'accent'};
      case 'bar':
        return {'type': 'bar', 'ch': 'oil_temp', 'x': 133, 'y': 330, 'w': 200, 'h': 10};
      case 'bars':
        return {'type': 'bars', 'chs': ['knock1', 'knock2', 'knock3', 'knock4'], 'x': 118, 'y': 290, 'w': 44, 'h': 80, 'gap': 18};
      case 'graph':
        return {'type': 'graph', 'ch': 'boost', 'x': 133, 'y': 330, 'w': 200, 'h': 40, 'seconds': 10};
      case 'gear':
        return {'type': 'gear', 'x': 233, 'y': 345, 'font': 'l', 'color': 'warn'};
      case 'shift':
        return {'type': 'shift', 'r': 230};
      case 'peak':
        return {'type': 'peak', 'ch': 'boost', 'x': 233, 'y': 362, 'font': 's', 'dec': 1, 'color': 'warn'};
      case 'app':
        return {'type': 'app', 'app': 'gmeter'};
    }
    return {'type': type};
  }
}
