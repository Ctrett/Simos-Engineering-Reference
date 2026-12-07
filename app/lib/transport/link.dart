import 'dart:async';
import 'dart:typed_data';

import '../protocol/packets.dart';

/// A device seen while scanning.
class DiscoveredHalo {
  final String id; // transport id (MAC on Android, UUID on iOS, "demo-..." for demo)
  final HaloAdvert advert;
  final int rssi;
  final bool demo;
  const DiscoveredHalo(
      {required this.id, required this.advert, this.rssi = 0, this.demo = false});

  String get name => advert.name;
}

enum LinkState { disconnected, connecting, connected }

/// Byte-level connection to one Halo device: the four GATT characteristics
/// of protocol.md section 2. Implemented by [BleLink] (real hardware) and
/// [DemoLink] (simulated device). Everything above this (framing, file
/// transfer, OTA) lives in [HaloSession] and is shared by both.
abstract class HaloLink {
  String get id;
  Stream<LinkState> get state;
  LinkState get currentState;

  /// Negotiated ATT MTU (valid after [connect]).
  int get mtu;

  Future<void> connect();
  Future<void> disconnect();

  Future<Uint8List> readInfo();

  Stream<Uint8List> get cmdNotifications;
  Stream<Uint8List> get liveNotifications;
  Stream<Uint8List> get bulkNotifications;

  Future<void> writeCmd(Uint8List data);

  /// Write without response on `bulk`.
  Future<void> writeBulk(Uint8List data);
}

/// Scans for Halo devices.
abstract class HaloScanner {
  /// Emits the current list of devices (deduplicated) while scanning.
  Stream<List<DiscoveredHalo>> scan();
  HaloLink linkFor(DiscoveredHalo d);
}
