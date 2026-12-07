import '../gen/channels_gen.dart';

enum PressureUnit { psi, bar, kpa }

enum TempUnit { f, c }

enum SpeedUnit { mph, kmh }

/// Per-gauge / per-app display units (`units` settings key in protocol.md).
class DisplayUnits {
  final PressureUnit pressure;
  final TempUnit temp;
  final SpeedUnit speed;

  const DisplayUnits(
      {this.pressure = PressureUnit.psi,
      this.temp = TempUnit.f,
      this.speed = SpeedUnit.mph});

  static const metric = DisplayUnits(
      pressure: PressureUnit.bar, temp: TempUnit.c, speed: SpeedUnit.kmh);

  DisplayUnits copyWith(
          {PressureUnit? pressure, TempUnit? temp, SpeedUnit? speed}) =>
      DisplayUnits(
          pressure: pressure ?? this.pressure,
          temp: temp ?? this.temp,
          speed: speed ?? this.speed);

  /// Wire format: `{"pressure":"psi"|"bar"|"kpa","temp":"f"|"c","speed":"mph"|"kmh"}`.
  Map<String, dynamic> toJson() =>
      {'pressure': pressure.name, 'temp': temp.name, 'speed': speed.name};

  factory DisplayUnits.fromJson(Map<String, dynamic>? j) {
    if (j == null) return const DisplayUnits();
    T pick<T extends Enum>(List<T> vs, Object? v, T d) =>
        vs.firstWhere((e) => e.name == v, orElse: () => d);
    return DisplayUnits(
      pressure: pick(PressureUnit.values, j['pressure'], PressureUnit.psi),
      temp: pick(TempUnit.values, j['temp'], TempUnit.f),
      speed: pick(SpeedUnit.values, j['speed'], SpeedUnit.mph),
    );
  }

  @override
  bool operator ==(Object other) =>
      other is DisplayUnits &&
      other.pressure == pressure &&
      other.temp == temp &&
      other.speed == speed;

  @override
  int get hashCode => Object.hash(pressure, temp, speed);

  /// Base value -> display value.
  double toDisplay(Unit u, double v) {
    switch (u) {
      case Unit.kpa:
        switch (pressure) {
          case PressureUnit.psi:
            return v * 0.1450377377;
          case PressureUnit.bar:
            return v / 100.0;
          case PressureUnit.kpa:
            return v;
        }
      case Unit.c:
        return temp == TempUnit.f ? v * 9 / 5 + 32 : v;
      case Unit.kmh:
        return speed == SpeedUnit.mph ? v / 1.609344 : v;
      default:
        return v;
    }
  }

  /// Display value -> base value.
  double toBase(Unit u, double v) {
    switch (u) {
      case Unit.kpa:
        switch (pressure) {
          case PressureUnit.psi:
            return v / 0.1450377377;
          case PressureUnit.bar:
            return v * 100.0;
          case PressureUnit.kpa:
            return v;
        }
      case Unit.c:
        return temp == TempUnit.f ? (v - 32) * 5 / 9 : v;
      case Unit.kmh:
        return speed == SpeedUnit.mph ? v * 1.609344 : v;
      default:
        return v;
    }
  }

  String label(Unit u) {
    switch (u) {
      case Unit.kpa:
        return const {
          PressureUnit.psi: 'psi',
          PressureUnit.bar: 'bar',
          PressureUnit.kpa: 'kPa'
        }[pressure]!;
      case Unit.c:
        return temp == TempUnit.f ? '°F' : '°C';
      case Unit.kmh:
        return speed == SpeedUnit.mph ? 'mph' : 'km/h';
      case Unit.rpm:
        return 'rpm';
      case Unit.pct:
        return '%';
      case Unit.deg:
        return '°';
      case Unit.lambda:
        return 'λ';
      case Unit.v:
        return 'V';
      case Unit.nm:
        return 'Nm';
      case Unit.krpm:
        return 'krpm';
      case Unit.gear:
        return '';
      case Unit.g:
        return 'g';
      case Unit.m:
        return 'm';
      case Unit.s:
        return 's';
      case Unit.degCoord:
        return '°';
      case Unit.count:
        return '';
    }
  }

  /// Sensible default decimals for a channel in display units.
  int decimals(ChannelInfo c) {
    switch (c.unit) {
      case Unit.lambda:
        return 2;
      case Unit.g:
        return 2;
      case Unit.kpa:
        return pressure == PressureUnit.bar ? 2 : (pressure == PressureUnit.psi ? 1 : 0);
      case Unit.v:
      case Unit.s:
        return 1;
      case Unit.degCoord:
        return 5;
      case Unit.deg:
        return 1;
      default:
        return c.key == 'afr' ? 1 : 0;
    }
  }
}

/// Unit name as written in the log CSV header (`key[unit]`), base units.
String baseUnitTag(Unit u) => switch (u) {
      Unit.degCoord => 'deg_coord',
      _ => u.name,
    };

Unit? unitFromTag(String tag) {
  for (final u in Unit.values) {
    if (baseUnitTag(u) == tag) return u;
  }
  return null;
}
