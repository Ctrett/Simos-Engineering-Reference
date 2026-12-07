import '../gen/channels_gen.dart';

/// Evaluates the `formula` strings of derived channels in channels.yaml
/// (e.g. `map - baro`, `min(knock1,knock2,knock3,knock4)`, `lambda * 14.7`).
///
/// Grammar: numbers, channel keys, + - * /, parentheses, min(...), max(...),
/// abs(...). Any missing input gives NaN.
class Formula {
  final String source;
  final _Node _root;
  final Set<String> inputs;

  Formula._(this.source, this._root, this.inputs);

  factory Formula.parse(String src) {
    final p = _Parser(src);
    final node = p.parseExpr();
    p.skipWs();
    if (!p.atEnd) throw FormatException('trailing input in "$src" at ${p.i}');
    return Formula._(src, node, p.idents);
  }

  double eval(double? Function(String key) lookup) => _root.eval(lookup);
}

abstract class _Node {
  double eval(double? Function(String) l);
}

class _Num extends _Node {
  final double v;
  _Num(this.v);
  @override
  double eval(l) => v;
}

class _Var extends _Node {
  final String k;
  _Var(this.k);
  @override
  double eval(l) => l(k) ?? double.nan;
}

class _Bin extends _Node {
  final String op;
  final _Node a, b;
  _Bin(this.op, this.a, this.b);
  @override
  double eval(l) {
    final x = a.eval(l), y = b.eval(l);
    switch (op) {
      case '+':
        return x + y;
      case '-':
        return x - y;
      case '*':
        return x * y;
      default:
        return x / y;
    }
  }
}

class _Neg extends _Node {
  final _Node a;
  _Neg(this.a);
  @override
  double eval(l) => -a.eval(l);
}

class _Call extends _Node {
  final String f;
  final List<_Node> args;
  _Call(this.f, this.args);
  @override
  double eval(l) {
    final vs = args.map((a) => a.eval(l)).toList();
    if (vs.any((v) => v.isNaN)) return double.nan;
    switch (f) {
      case 'min':
        return vs.reduce((a, b) => a < b ? a : b);
      case 'max':
        return vs.reduce((a, b) => a > b ? a : b);
      case 'abs':
        return vs.first.abs();
    }
    return double.nan;
  }
}

class _Parser {
  final String s;
  int i = 0;
  final Set<String> idents = {};
  _Parser(this.s);

  bool get atEnd => i >= s.length;

  void skipWs() {
    while (!atEnd && s[i] == ' ') {
      i++;
    }
  }

  _Node parseExpr() {
    var n = parseTerm();
    for (;;) {
      skipWs();
      if (!atEnd && (s[i] == '+' || s[i] == '-')) {
        final op = s[i++];
        n = _Bin(op, n, parseTerm());
      } else {
        return n;
      }
    }
  }

  _Node parseTerm() {
    var n = parseFactor();
    for (;;) {
      skipWs();
      if (!atEnd && (s[i] == '*' || s[i] == '/')) {
        final op = s[i++];
        n = _Bin(op, n, parseFactor());
      } else {
        return n;
      }
    }
  }

  _Node parseFactor() {
    skipWs();
    if (atEnd) throw FormatException('unexpected end in "$s"');
    final c = s[i];
    if (c == '-') {
      i++;
      return _Neg(parseFactor());
    }
    if (c == '(') {
      i++;
      final n = parseExpr();
      skipWs();
      _expect(')');
      return n;
    }
    final num = RegExp(r'\d+(\.\d+)?').matchAsPrefix(s, i);
    if (num != null) {
      i = num.end;
      return _Num(double.parse(num.group(0)!));
    }
    final id = RegExp(r'[A-Za-z_][A-Za-z0-9_]*').matchAsPrefix(s, i);
    if (id != null) {
      i = id.end;
      final name = id.group(0)!;
      skipWs();
      if (!atEnd && s[i] == '(') {
        i++;
        final args = <_Node>[parseExpr()];
        skipWs();
        while (!atEnd && s[i] == ',') {
          i++;
          args.add(parseExpr());
          skipWs();
        }
        _expect(')');
        return _Call(name, args);
      }
      idents.add(name);
      return _Var(name);
    }
    throw FormatException('unexpected "$c" in "$s"');
  }

  void _expect(String c) {
    if (atEnd || s[i] != c) throw FormatException('expected $c in "$s"');
    i++;
  }
}

/// All derived channels from the generated table, with parsed formulas.
class Derived {
  static final Map<int, Formula> formulas = {
    for (final c in Channels.all)
      if (c.formula != null) c.id: Formula.parse(c.formula!),
  };

  static bool isDerived(int id) => formulas.containsKey(id);

  /// Wire channels needed to show [ids] (derived ones are replaced by their
  /// inputs, recursively).
  static Set<int> sourcesFor(Iterable<int> ids) {
    final out = <int>{};
    void add(int id) {
      final f = formulas[id];
      if (f == null) {
        out.add(id);
        return;
      }
      for (final k in f.inputs) {
        final c = Channels.byKey[k];
        if (c != null) add(c.id);
      }
    }

    ids.forEach(add);
    return out;
  }

  /// Adds/updates every derived channel in [values] (base units, by id).
  static void compute(Map<int, double> values) {
    double? lookup(String k) {
      final c = Channels.byKey[k];
      return c == null ? null : values[c.id];
    }

    formulas.forEach((id, f) {
      final v = f.eval(lookup);
      values[id] = v;
    });
  }
}
