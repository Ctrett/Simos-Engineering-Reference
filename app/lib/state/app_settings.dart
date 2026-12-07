import 'dart:convert';
import 'dart:io';

import 'package:flutter/foundation.dart';

import '../protocol/units.dart';

/// App-wide preferences (not device settings), stored as JSON in the app
/// documents directory.
class AppSettings extends ChangeNotifier {
  final File? _file;
  DisplayUnits _units = const DisplayUnits();
  List<String> _liveTiles = List.of(defaultTiles);
  int _liveRate = 20;

  static const defaultTiles = [
    'boost', 'rpm', 'speed', 'gear', 'lambda', 'afr', 'oil_temp', 'coolant',
    'iat', 'ign', 'knock_max', 'pedal', 'torque', 'batt',
  ];

  AppSettings([this._file]);

  DisplayUnits get units => _units;
  List<String> get liveTiles => List.unmodifiable(_liveTiles);
  int get liveRate => _liveRate;

  set units(DisplayUnits u) {
    _units = u;
    _changed();
  }

  set liveTiles(List<String> t) {
    _liveTiles = List.of(t);
    _changed();
  }

  set liveRate(int hz) {
    _liveRate = hz;
    _changed();
  }

  Future<void> load() async {
    final f = _file;
    if (f == null || !await f.exists()) return;
    try {
      final j = jsonDecode(await f.readAsString()) as Map<String, dynamic>;
      _units = DisplayUnits.fromJson(j['units'] as Map<String, dynamic>?);
      _liveTiles = (j['live_tiles'] as List?)?.map((e) => e.toString()).toList() ?? _liveTiles;
      _liveRate = (j['live_rate'] as num?)?.toInt() ?? _liveRate;
      notifyListeners();
    } catch (_) {}
  }

  void _changed() {
    notifyListeners();
    final f = _file;
    if (f == null) return;
    f.writeAsString(jsonEncode({
      'units': _units.toJson(),
      'live_tiles': _liveTiles,
      'live_rate': _liveRate,
    })).ignore();
  }
}
