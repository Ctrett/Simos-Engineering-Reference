import 'dart:convert';
import 'dart:typed_data';

/// Little-endian byte writer (protocol.md: all multi-byte numbers are LE).
class ByteWriter {
  final BytesBuilder _b = BytesBuilder(copy: false);

  void u8(int v) => _b.addByte(v & 0xFF);

  void u16(int v) {
    _b.addByte(v & 0xFF);
    _b.addByte((v >> 8) & 0xFF);
  }

  void u32(int v) {
    final d = ByteData(4)..setUint32(0, v & 0xFFFFFFFF, Endian.little);
    _b.add(d.buffer.asUint8List());
  }

  void f32(double v) {
    final d = ByteData(4)..setFloat32(0, v, Endian.little);
    _b.add(d.buffer.asUint8List());
  }

  void f64(double v) {
    final d = ByteData(8)..setFloat64(0, v, Endian.little);
    _b.add(d.buffer.asUint8List());
  }

  void bytes(List<int> v) => _b.add(v);

  void utf8String(String s) => _b.add(utf8.encode(s));

  int get length => _b.length;

  Uint8List toBytes() => _b.toBytes();
}

class ByteReader {
  final Uint8List data;
  final ByteData _d;
  int pos;

  ByteReader(this.data, [this.pos = 0])
      : _d = ByteData.sublistView(data);

  int get remaining => data.length - pos;

  void _need(int n) {
    if (remaining < n) {
      throw FormatException('need $n bytes at $pos, have $remaining');
    }
  }

  int u8() {
    _need(1);
    return data[pos++];
  }

  int u16() {
    _need(2);
    final v = _d.getUint16(pos, Endian.little);
    pos += 2;
    return v;
  }

  int u32() {
    _need(4);
    final v = _d.getUint32(pos, Endian.little);
    pos += 4;
    return v;
  }

  double f32() {
    _need(4);
    final v = _d.getFloat32(pos, Endian.little);
    pos += 4;
    return v;
  }

  double f64() {
    _need(8);
    final v = _d.getFloat64(pos, Endian.little);
    pos += 8;
    return v;
  }

  Uint8List take(int n) {
    _need(n);
    final v = Uint8List.sublistView(data, pos, pos + n);
    pos += n;
    return v;
  }

  Uint8List rest() => take(remaining);
}

String hex(List<int> b) =>
    b.map((e) => e.toRadixString(16).padLeft(2, '0')).join();
