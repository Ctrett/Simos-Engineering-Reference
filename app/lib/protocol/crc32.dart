import 'dart:typed_data';

/// CRC-32 (IEEE 802.3, reflected, poly 0xEDB88320, init/xorout 0xFFFFFFFF) —
/// the same CRC as zlib / esp_rom_crc32_le. protocol.md does not name the
/// variant; this is the assumption (see README "Spec questions").
class Crc32 {
  static final Uint32List _table = _makeTable();

  static Uint32List _makeTable() {
    final t = Uint32List(256);
    for (var n = 0; n < 256; n++) {
      var c = n;
      for (var k = 0; k < 8; k++) {
        c = (c & 1) != 0 ? 0xEDB88320 ^ (c >> 1) : c >> 1;
      }
      t[n] = c;
    }
    return t;
  }

  int _crc = 0xFFFFFFFF;

  void add(List<int> data, [int start = 0, int? end]) {
    var c = _crc;
    final e = end ?? data.length;
    for (var i = start; i < e; i++) {
      c = _table[(c ^ data[i]) & 0xFF] ^ (c >> 8);
    }
    _crc = c;
  }

  int get value => (_crc ^ 0xFFFFFFFF) & 0xFFFFFFFF;

  static int of(List<int> data, [int start = 0, int? end]) =>
      (Crc32()..add(data, start, end)).value;
}
