import 'dart:io';

import 'package:flutter/foundation.dart';
import 'package:flutter/services.dart' show rootBundle;

import '../protocol/layout.dart';
import '../protocol/log_csv.dart';

/// Built-in layouts (assets/layouts, copied from spec/layouts) and the
/// user's own layouts (JSON files in `<docs>/layouts`).
class LayoutStore extends ChangeNotifier {
  static const builtinNames = [
    'boost', 'rpm', 'temps', 'lambda', 'timing', 'gmeter', 'perf', 'lap', 'status'
  ];

  final Directory? dir;
  final Map<String, String> builtinJson = {}; // stem -> json
  final Map<String, Layout> _user = {}; // stem -> layout

  LayoutStore(this.dir);

  List<Layout> get builtins => [
        for (final n in builtinNames)
          if (builtinJson[n] != null) Layout.parse(builtinJson[n]!),
      ];

  List<Layout> get userLayouts => _user.values.toList()
    ..sort((a, b) => a.name.compareTo(b.name));

  bool isUser(String stem) => _user.containsKey(stem);

  Future<void> load() async {
    for (final n in builtinNames) {
      try {
        builtinJson[n] = await rootBundle.loadString('assets/layouts/$n.json');
      } catch (_) {}
    }
    final d = dir;
    if (d != null && await d.exists()) {
      await for (final f in d.list()) {
        if (f is File && f.path.endsWith('.json')) {
          try {
            final l = Layout.parse(await f.readAsString());
            _user[l.fileStem] = l;
          } catch (_) {}
        }
      }
    }
    notifyListeners();
  }

  Future<void> save(Layout l) async {
    _user[l.fileStem] = l.copy();
    final d = dir;
    if (d != null) {
      await d.create(recursive: true);
      await File('${d.path}/${l.fileStem}.json').writeAsString(l.encode());
    }
    notifyListeners();
  }

  Future<void> delete(String stem) async {
    _user.remove(stem);
    final d = dir;
    if (d != null) {
      final f = File('${d.path}/$stem.json');
      if (await f.exists()) await f.delete();
    }
    notifyListeners();
  }

  /// Finds a layout by file stem: user copy first, then built-in.
  Layout? byStem(String stem) {
    final u = _user[stem];
    if (u != null) return u.copy();
    final b = builtinJson[stem];
    return b == null ? null : Layout.parse(b);
  }
}

class LocalLog {
  final File file;
  final String device;
  final int size;
  final DateTime modified;
  LocalLog(this.file, this.device, this.size, this.modified);
  String get name => file.uri.pathSegments.last;
}

/// Downloaded logs: `<docs>/logs/<device id>/<name>.csv`.
class LogStore extends ChangeNotifier {
  final Directory? dir;
  List<LocalLog> _logs = [];
  LogStore(this.dir);

  List<LocalLog> get logs => _logs;

  Future<void> load() async {
    final d = dir;
    final out = <LocalLog>[];
    if (d != null && await d.exists()) {
      await for (final e in d.list(recursive: true)) {
        if (e is File && e.path.endsWith('.csv')) {
          final st = await e.stat();
          final dev = e.parent.uri.pathSegments.where((s) => s.isNotEmpty).last;
          out.add(LocalLog(e, dev, st.size, st.modified));
        }
      }
    }
    out.sort((a, b) => b.name.compareTo(a.name));
    _logs = out;
    notifyListeners();
  }

  bool has(String device, String name) =>
      _logs.any((l) => l.device == device && l.name == name);

  Future<LocalLog> save(String device, String name, Uint8List data) async {
    final d = dir ?? Directory.systemTemp;
    final f = File('${d.path}/$device/$name');
    await f.parent.create(recursive: true);
    await f.writeAsBytes(data);
    await load();
    return _logs.firstWhere((l) => l.file.path == f.path);
  }

  Future<void> delete(LocalLog l) async {
    if (await l.file.exists()) await l.file.delete();
    await load();
  }

  static Future<HaloLog> parseFile(File f) async {
    final text = await f.readAsString();
    return compute(HaloLog.parse, text);
  }
}
