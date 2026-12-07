import 'dart:async';
import 'dart:collection';

import 'package:flutter/foundation.dart';

import '../gen/channels_gen.dart';
import '../protocol/derived.dart';
import '../protocol/packets.dart';
import '../transport/session.dart';
import '../transport/simulator.dart';

class Sample {
  final double t;
  final double v;
  const Sample(this.t, this.v);
}

/// Latest channel values (base units), short history for graphs, peaks and
/// the shift-light stage. Fed by the connected device's `live` stream, or by
/// the local simulator when nothing is connected (so the editor and live
/// screen always move).
class LiveData extends ChangeNotifier {
  static const historySeconds = 60.0;
  static const staleAfter = 2.0; // protocol.md: values valid for 2 s

  final Map<int, double> _values = {};
  final Map<int, double> _stamp = {};
  final Map<int, ListQueue<Sample>> _history = {};
  final Map<int, double> _peaks = {};
  final Stopwatch _clock = Stopwatch()..start();
  final CarSimulator _sim = CarSimulator();
  final Map<String, Set<String>> _demand = {};

  List<num> shiftStages = const [5800, 6000, 6200, 6400];
  HaloSession? _session;
  StreamSubscription<List<ChannelValue>>? _liveSub;
  Timer? _simTimer;
  Timer? _resubDebounce;
  bool _notifyQueued = false;
  bool _frozen = false;
  double _frozenT = 0;
  int rateHz = 20;
  String? error;

  LiveData();

  /// True when values come from the in-app simulator, not a device.
  bool get simulated => _session == null;

  double get now => _frozen ? _frozenT : _clock.elapsedMicroseconds / 1e6;

  // ------------------------------------------------------------ sources

  void attach(HaloSession? s) {
    if (identical(s, _session)) return;
    _liveSub?.cancel();
    _liveSub = null;
    _session = s;
    _values.clear();
    _stamp.clear();
    _history.clear();
    _peaks.clear();
    if (s == null) {
      _startSim();
    } else {
      _simTimer?.cancel();
      _simTimer = null;
      _liveSub = s.live.listen(_onValues);
      _resubscribe();
      s.get('shift').then((v) {
        if (v is Map && v['rpm'] is List) {
          shiftStages = (v['rpm'] as List).cast<num>();
        }
      }).catchError((_) {});
    }
    notifyListeners();
  }

  void _startSim() {
    if (_frozen) return;
    _simTimer?.cancel();
    _simTimer = Timer.periodic(Duration(milliseconds: 1000 ~/ rateHz), (_) {
      final t = now;
      final v = _sim.valuesAt(t);
      _ingest(t, v);
    });
  }

  /// Screens say which channel keys they show; the device is asked only for
  /// the union (demand-driven polling, architecture.md).
  void setDemand(String owner, Set<String> keys) {
    if (setEquals(_demand[owner], keys)) return;
    _demand[owner] = keys;
    _resubDebounce?.cancel();
    _resubDebounce = Timer(const Duration(milliseconds: 150), _resubscribe);
  }

  void clearDemand(String owner) => setDemand(owner, const {});

  Set<int> get wantedWireChannels {
    final ids = <int>{};
    for (final s in _demand.values) {
      for (final k in s) {
        final c = Channels.byKey[k];
        if (c != null) ids.add(c.id);
      }
    }
    ids.add(Channels.rpm.id); // always: shift light + engine-running check
    return Derived.sourcesFor(ids);
  }

  Future<void> _resubscribe() async {
    final s = _session;
    if (s == null) return;
    try {
      final ch = wantedWireChannels.toList()..sort();
      await s.startLive(rateHz, ch);
      error = null;
    } catch (e) {
      error = e.toString();
      notifyListeners();
    }
  }

  void _onValues(List<ChannelValue> vals) {
    if (vals.isEmpty || _frozen) return;
    _ingest(now, {for (final v in vals) v.channel: v.value});
  }

  void _ingest(double t, Map<int, double> wire) {
    // Derived channels need the previous values of inputs not in this packet.
    final merged = Map<int, double>.from(_values)..addAll(wire);
    Derived.compute(merged);
    final changed = <int>{...wire.keys, ...Derived.formulas.keys};
    for (final id in changed) {
      final v = merged[id];
      if (v == null) continue;
      _values[id] = v;
      _stamp[id] = t;
      if (!v.isNaN) {
        final p = _peaks[id];
        if (p == null || v > p) _peaks[id] = v;
      }
      final h = _history.putIfAbsent(id, () => ListQueue<Sample>());
      if (h.isEmpty || t - h.last.t >= 0.03) h.add(Sample(t, v));
      while (h.isNotEmpty && t - h.first.t > historySeconds) {
        h.removeFirst();
      }
    }
    _queueNotify();
  }

  void _queueNotify() {
    if (_notifyQueued) return;
    _notifyQueued = true;
    Timer(const Duration(milliseconds: 30), () {
      _notifyQueued = false;
      notifyListeners();
    });
  }

  /// Fills values and history from the simulator for time [t] and stops the
  /// clock there (screenshots / golden tests).
  void freezeAt(double t) {
    _frozen = true;
    _frozenT = t;
    _simTimer?.cancel();
    _simTimer = null;
    _values.clear();
    _history.clear();
    _peaks.clear();
    for (var x = t - historySeconds; x <= t + 1e-9; x += 0.05) {
      final v = _sim.valuesAt(x < 0 ? 0 : x);
      Derived.compute(v);
      v.forEach((id, val) {
        _values[id] = val;
        _stamp[id] = t;
        final p = _peaks[id];
        if (p == null || val > p) _peaks[id] = val;
        _history.putIfAbsent(id, () => ListQueue<Sample>()).add(Sample(x, val));
      });
    }
    notifyListeners();
  }

  void start() {
    if (_session == null) _startSim();
  }

  // ------------------------------------------------------------ queries

  /// Base-unit value, or null if missing/stale/NaN.
  double? value(int id) {
    final v = _values[id];
    if (v == null || v.isNaN) return null;
    final st = _stamp[id] ?? -1e9;
    if (!_frozen && now - st > staleAfter) return null;
    return v;
  }

  double? valueByKey(String key) {
    final c = Channels.byKey[key];
    return c == null ? null : value(c.id);
  }

  double? peak(int id) => _peaks[id];
  double? peakByKey(String key) {
    final c = Channels.byKey[key];
    return c == null ? null : _peaks[c.id];
  }

  void resetPeaks() {
    _peaks.clear();
    notifyListeners();
  }

  Iterable<Sample> history(int id, double seconds) {
    final h = _history[id];
    if (h == null) return const [];
    final from = now - seconds;
    return h.where((s) => s.t >= from);
  }

  int get shiftLevel {
    final rpm = value(Channels.rpm.id);
    if (rpm == null) return 0;
    return CarSimulator.shiftLevel(rpm, shiftStages);
  }

  @override
  void dispose() {
    _simTimer?.cancel();
    _liveSub?.cancel();
    _resubDebounce?.cancel();
    super.dispose();
  }
}
