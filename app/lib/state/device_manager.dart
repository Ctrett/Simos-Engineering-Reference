import 'dart:async';

import 'package:flutter/foundation.dart';

import '../protocol/packets.dart';
import '../transport/link.dart';
import '../transport/session.dart';

/// Devices seen on the radio, grouped by car network, plus the one we're
/// connected to.
class DeviceManager extends ChangeNotifier {
  final HaloScanner demoScanner;
  final HaloScanner? bleScanner;

  final Map<String, DiscoveredHalo> _found = {};
  StreamSubscription<List<DiscoveredHalo>>? _bleSub;
  bool _scanning = false;
  String? scanError;

  HaloSession? _session;
  DiscoveredHalo? _connected;
  LinkState _state = LinkState.disconnected;
  StreamSubscription<LinkState>? _stateSub;
  String? connectError;
  String? _connectingId;

  DeviceManager({required this.demoScanner, this.bleScanner}) {
    demoScanner.scan().listen((l) {
      for (final d in l) {
        _found[d.id] = d;
      }
      notifyListeners();
    });
  }

  bool get scanning => _scanning;
  HaloSession? get session => _state == LinkState.connected ? _session : null;
  DiscoveredHalo? get connected => session == null ? null : _connected;
  DeviceInfo? get info => session?.info;
  LinkState get linkState => _state;
  String? get connectingId => _connectingId;
  bool get bleAvailable => bleScanner != null;

  List<DiscoveredHalo> get devices => _found.values.toList()
    ..sort((a, b) {
      if (a.demo != b.demo) return a.demo ? 1 : -1;
      return b.rssi.compareTo(a.rssi);
    });

  /// Devices grouped by network id (hex). Devices without manufacturer data
  /// go under "".
  Map<String, List<DiscoveredHalo>> get byNetwork {
    final m = <String, List<DiscoveredHalo>>{};
    for (final d in devices) {
      m.putIfAbsent(d.advert.networkHex, () => []).add(d);
    }
    return m;
  }

  void startScan() {
    final s = bleScanner;
    if (s == null || _scanning) return;
    scanError = null;
    _scanning = true;
    notifyListeners();
    _bleSub = s.scan().listen((l) {
      for (final d in l) {
        _found[d.id] = d;
      }
      notifyListeners();
    }, onError: (Object e) {
      scanError = e.toString();
      stopScan();
    });
    Timer(const Duration(seconds: 15), stopScan);
  }

  void stopScan() {
    _bleSub?.cancel();
    _bleSub = null;
    if (_scanning) {
      _scanning = false;
      notifyListeners();
    }
  }

  Future<void> connect(DiscoveredHalo d) async {
    await disconnect();
    stopScan();
    connectError = null;
    _connectingId = d.id;
    _state = LinkState.connecting;
    notifyListeners();
    final link = (d.demo ? demoScanner : bleScanner!).linkFor(d);
    final s = HaloSession(link);
    try {
      _stateSub = link.state.listen((st) {
        _state = st;
        if (st == LinkState.disconnected) {
          _session = null;
          _connected = null;
        }
        notifyListeners();
      });
      await s.open();
      _session = s;
      _connected = d;
      _state = LinkState.connected;
    } catch (e) {
      connectError = e.toString();
      _state = LinkState.disconnected;
      _stateSub?.cancel().ignore();
    }
    _connectingId = null;
    notifyListeners();
  }

  Future<void> disconnect() async {
    final s = _session;
    _session = null;
    _connected = null;
    _stateSub?.cancel().ignore();
    _stateSub = null;
    if (s != null) {
      await s.close();
    }
    _state = LinkState.disconnected;
    notifyListeners();
  }

  /// Re-reads INFO (e.g. after a rename or OTA).
  Future<void> refreshInfo() async {
    await session?.queryInfo();
    notifyListeners();
  }
}
