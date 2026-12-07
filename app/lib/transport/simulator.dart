import 'dart:math' as math;

import '../gen/channels_gen.dart';

/// Deterministic fake car: a 30 s drive cycle (full-throttle pull, lift,
/// cruise) on a closed loop. `valuesAt(t)` is stateless, so the same time
/// always gives the same values (handy for screenshots and tests).
/// Values are in base units, keyed by wire channel id. Derived channels are
/// NOT produced (they are computed by the receiver, as on the real system).
class CarSimulator {
  static const cycle = 30.0;
  static const _kmhPer1000 = [8.0, 13.5, 19.0, 25.0, 31.0, 37.0];
  static const trackLat = 50.3356, trackLon = 6.9475; // somewhere in the Eifel

  static double _n(double t, double f, [double phase = 0]) =>
      math.sin(t * f + phase) * 0.6 + math.sin(t * f * 2.7 + phase * 1.3) * 0.4;

  static double _speed(double p) {
    if (p < 10) return 60 + 130 * math.pow(p / 10, 0.8).toDouble();
    if (p < 14) return 190 - 30 * ((p - 10) / 4);
    return 160 - 100 * ((p - 14) / 16);
  }

  Map<int, double> valuesAt(double t) {
    final p = t % cycle;
    final pull = p < 10;
    final lift = p >= 10 && p < 14;
    final speed = _speed(p);
    final accel = (_speed((p + 0.05) % cycle) - _speed(p)) / 0.05; // km/h/s

    // Gear: during the pull use the lowest gear that keeps rpm under 6600,
    // otherwise the highest that keeps rpm above 1700.
    var gear = 1;
    if (pull) {
      for (var g = 1; g <= 6; g++) {
        gear = g;
        if (speed / _kmhPer1000[g - 1] * 1000 <= 6600) break;
      }
    } else {
      for (var g = 6; g >= 1; g--) {
        gear = g;
        if (speed / _kmhPer1000[g - 1] * 1000 >= 1700) break;
      }
    }
    final rpm = speed / _kmhPer1000[gear - 1] * 1000 + _n(t, 9) * 15;
    final pedal = pull ? 100.0 : (lift ? 0.0 : 22 + _n(t, 0.7) * 6);
    final spool = pull ? (1 - math.exp(-p / 1.1)) * ((rpm - 1800) / 2200).clamp(0.0, 1.0) : 0.0;
    const baro = 100.4;
    final map = pull ? 95 + 158 * spool + _n(t, 13) * 2 : (lift ? 32 + _n(t, 5) * 2 : 62 + pedal * 0.8);
    final mapTarget = pull ? 255.0 : map + 4;
    final lambda = pull ? 0.82 + _n(t, 3) * 0.01 : (lift ? 1.4 : 1.0 + _n(t, 6) * 0.012);
    final lambdaTarget = pull ? 0.82 : 1.0;
    final ign = pull ? 4 + rpm / 1000 * 1.4 : (lift ? 6.0 : 28 + _n(t, 2) * 3);
    double knock(int cyl) {
      if (!pull) return 0;
      final k = math.sin(t * 1.9 + cyl * 2.1);
      return k > 0.85 ? -((k - 0.85) / 0.15) * (cyl == 3 ? 3.5 : 2.0) : 0;
    }

    final angle = (t / (cycle * 3)) * 2 * math.pi; // one lap per 90 s
    final rr = 0.012 * (1 + 0.25 * math.sin(3 * angle));
    final lat = trackLat + rr * math.sin(angle);
    final lon = trackLon + rr * 1.55 * math.cos(angle);
    final course = ((-angle * 180 / math.pi) % 360 + 360) % 360;
    final lapT = t % (cycle * 3);

    return {
      Channels.rpm.id: rpm,
      Channels.map.id: map,
      Channels.mapTarget.id: mapTarget,
      Channels.baro.id: baro,
      Channels.lambda.id: lambda,
      Channels.lambdaTarget.id: lambdaTarget,
      Channels.ign.id: ign,
      Channels.speed.id: speed,
      Channels.pedal.id: pedal,
      Channels.coolant.id: 91 + _n(t, 0.05) * 2,
      Channels.oilTemp.id: 104 + _n(t, 0.03) * 8 + (pull ? p * 0.3 : 0),
      Channels.iat.id: 34 + spool * 12 + _n(t, 0.1),
      Channels.knock1.id: knock(1),
      Channels.knock2.id: knock(2),
      Channels.knock3.id: knock(3),
      Channels.knock4.id: knock(4),
      Channels.batt.id: 14.2 + _n(t, 0.4) * 0.08,
      Channels.turboSpeed.id: 35 + 150 * spool + _n(t, 4) * 2,
      Channels.wastegate.id: pull ? 15 + 70 * spool : 5,
      Channels.torque.id: pull ? 140 + 300 * spool : (lift ? 0.0 : 60 + pedal * 2),
      Channels.gear.id: gear.toDouble(),
      Channels.gpsSpeed.id: speed + _n(t, 1.1) * 0.6,
      Channels.gpsLat.id: lat,
      Channels.gpsLon.id: lon,
      Channels.gpsCourse.id: course,
      Channels.gpsSats.id: 14,
      Channels.gLat.id: (math.sin(angle * 3) * 0.55 + _n(t, 3) * 0.04),
      Channels.gLong.id: (accel / 35.3).clamp(-1.2, 1.2) + _n(t, 7) * 0.02,
      Channels.lapTime.id: lapT,
      Channels.lapDelta.id: math.sin(t / 20) * 1.4,
      Channels.perfElapsed.id: pull ? p : 0,
    };
  }

  /// Shift-light stage for [rpm] given stage thresholds (`shift` setting).
  static int shiftLevel(double rpm, List<num> stages) {
    var lvl = 0;
    for (var i = 0; i < stages.length; i++) {
      if (rpm >= stages[i]) lvl = i + 1;
    }
    return lvl;
  }
}
