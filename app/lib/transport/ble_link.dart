import 'dart:async';
import 'dart:io' show Platform;
import 'dart:typed_data';

import 'package:flutter_reactive_ble/flutter_reactive_ble.dart';
import 'package:permission_handler/permission_handler.dart';

import '../protocol/packets.dart';
import 'link.dart';

final _service = Uuid.parse(HaloUuids.service);
final _info = Uuid.parse(HaloUuids.info);
final _live = Uuid.parse(HaloUuids.live);
final _cmd = Uuid.parse(HaloUuids.cmd);
final _bulk = Uuid.parse(HaloUuids.bulk);

/// Asks for the runtime permissions BLE needs. Android 12+: BLUETOOTH_SCAN
/// (declared neverForLocation) + BLUETOOTH_CONNECT. Android <= 11: location.
Future<bool> ensureBlePermissions() async {
  if (!Platform.isAndroid && !Platform.isIOS) return false;
  if (Platform.isIOS) return true; // iOS shows its own Bluetooth prompt
  final statuses = await [
    Permission.bluetoothScan,
    Permission.bluetoothConnect,
    Permission.locationWhenInUse,
  ].request();
  final scan = statuses[Permission.bluetoothScan];
  final connect = statuses[Permission.bluetoothConnect];
  final loc = statuses[Permission.locationWhenInUse];
  // On Android 12+ location is not requested by us (maxSdkVersion=30 in the
  // manifest) and reports denied; on <= 11 the bluetooth ones report granted.
  final btOk = (scan?.isGranted ?? false) && (connect?.isGranted ?? false);
  return btOk || (loc?.isGranted ?? false);
}

class BleScanner implements HaloScanner {
  final FlutterReactiveBle ble;
  BleScanner(this.ble);

  @override
  Stream<List<DiscoveredHalo>> scan() {
    final found = <String, DiscoveredHalo>{};
    late StreamController<List<DiscoveredHalo>> ctl;
    StreamSubscription<DiscoveredDevice>? sub;
    ctl = StreamController<List<DiscoveredHalo>>(
      onListen: () async {
        if (!await ensureBlePermissions()) {
          ctl.addError(StateError('Bluetooth permission denied'));
          return;
        }
        sub = ble
            .scanForDevices(
                withServices: [_service],
                scanMode: ScanMode.lowLatency,
                requireLocationServicesEnabled: false)
            .listen((d) {
          final adv = HaloAdvert.parse(d.name, d.manufacturerData);
          if (adv == null) return;
          found[d.id] = DiscoveredHalo(id: d.id, advert: adv, rssi: d.rssi);
          ctl.add(found.values.toList());
        }, onError: ctl.addError);
      },
      onCancel: () => sub?.cancel(),
    );
    return ctl.stream;
  }

  @override
  HaloLink linkFor(DiscoveredHalo d) => BleLink(ble, d.id);
}

/// [HaloLink] over flutter_reactive_ble.
class BleLink implements HaloLink {
  final FlutterReactiveBle ble;
  @override
  final String id;
  int _mtu = 23;
  LinkState _cur = LinkState.disconnected;
  final _state = StreamController<LinkState>.broadcast();
  StreamSubscription<ConnectionStateUpdate>? _conn;
  final _cmdCtl = StreamController<Uint8List>.broadcast();
  final _liveCtl = StreamController<Uint8List>.broadcast();
  final _bulkCtl = StreamController<Uint8List>.broadcast();
  final List<StreamSubscription<List<int>>> _subs = [];

  BleLink(this.ble, this.id);

  QualifiedCharacteristic _q(Uuid c) =>
      QualifiedCharacteristic(serviceId: _service, characteristicId: c, deviceId: id);

  @override
  int get mtu => _mtu;
  @override
  Stream<LinkState> get state => _state.stream;
  @override
  LinkState get currentState => _cur;
  @override
  Stream<Uint8List> get cmdNotifications => _cmdCtl.stream;
  @override
  Stream<Uint8List> get liveNotifications => _liveCtl.stream;
  @override
  Stream<Uint8List> get bulkNotifications => _bulkCtl.stream;

  void _set(LinkState s) {
    _cur = s;
    _state.add(s);
  }

  @override
  Future<void> connect() async {
    if (!await ensureBlePermissions()) throw StateError('Bluetooth permission denied');
    _set(LinkState.connecting);
    final done = Completer<void>();
    _conn = ble
        .connectToDevice(
          id: id,
          servicesWithCharacteristicsToDiscover: {
            _service: [_info, _live, _cmd, _bulk]
          },
          connectionTimeout: const Duration(seconds: 12),
        )
        .listen((u) {
      switch (u.connectionState) {
        case DeviceConnectionState.connected:
          if (!done.isCompleted) done.complete();
        case DeviceConnectionState.disconnected:
          _set(LinkState.disconnected);
          if (!done.isCompleted) done.completeError(u.failure?.message ?? 'disconnected');
        default:
          break;
      }
    }, onError: (Object e) {
      _set(LinkState.disconnected);
      if (!done.isCompleted) done.completeError(e);
    });
    await done.future;
    try {
      _mtu = await ble.requestMtu(deviceId: id, mtu: 517);
    } catch (_) {
      _mtu = 23;
    }
    if (Platform.isAndroid) {
      try {
        await ble.requestConnectionPriority(
            deviceId: id, priority: ConnectionPriority.highPerformance);
      } catch (_) {}
    }
    // NOTE: protocol.md asks for 2M PHY; flutter_reactive_ble has no PHY API.
    // The device can request 2M itself (it's a peripheral-initiated update too).
    _subs.add(ble.subscribeToCharacteristic(_q(_cmd)).listen(
        (v) => _cmdCtl.add(Uint8List.fromList(v)),
        onError: (_) {}));
    _subs.add(ble.subscribeToCharacteristic(_q(_live)).listen(
        (v) => _liveCtl.add(Uint8List.fromList(v)),
        onError: (_) {}));
    _subs.add(ble.subscribeToCharacteristic(_q(_bulk)).listen(
        (v) => _bulkCtl.add(Uint8List.fromList(v)),
        onError: (_) {}));
    _set(LinkState.connected);
  }

  @override
  Future<void> disconnect() async {
    for (final s in _subs) {
      s.cancel().ignore();
    }
    _subs.clear();
    _conn?.cancel().ignore();
    _conn = null;
    _set(LinkState.disconnected);
  }

  @override
  Future<Uint8List> readInfo() async =>
      Uint8List.fromList(await ble.readCharacteristic(_q(_info)));

  @override
  Future<void> writeCmd(Uint8List data) =>
      ble.writeCharacteristicWithResponse(_q(_cmd), value: data);

  @override
  Future<void> writeBulk(Uint8List data) =>
      ble.writeCharacteristicWithoutResponse(_q(_bulk), value: data);
}
