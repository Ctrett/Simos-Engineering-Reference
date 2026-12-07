/// Alert limit convention (protocol.md `alerts`): a high limit has
/// `warn` < `crit`; a low limit (e.g. battery) is written with `crit` < `warn`,
/// optionally with `"below": true`.
class AlertLimit {
  final double? warn;
  final double? crit;
  final bool below;
  const AlertLimit({this.warn, this.crit, bool? below})
      : below = below ?? (warn != null && crit != null && crit < warn);

  factory AlertLimit.fromJson(Map j) => AlertLimit(
        warn: (j['warn'] as num?)?.toDouble(),
        crit: (j['crit'] as num?)?.toDouble(),
        below: j['below'] == true ? true : null,
      );

  /// 0 normal, 1 warn, 2 critical.
  int level(double v) {
    bool past(double? lim) => lim != null && (below ? v <= lim : v >= lim);
    if (past(crit)) return 2;
    if (past(warn)) return 1;
    return 0;
  }

  AlertLimit map(double Function(double) f) =>
      AlertLimit(warn: warn == null ? null : f(warn!), crit: crit == null ? null : f(crit!), below: below);
}
