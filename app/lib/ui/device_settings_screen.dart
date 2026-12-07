import 'package:material_ui/material_ui.dart';
import 'package:provider/provider.dart';

import '../gen/channels_gen.dart';
import '../protocol/packets.dart';
import '../protocol/units.dart';
import '../state/device_manager.dart';
import '../transport/session.dart';
import 'theme.dart';

/// GET/SET of the settings keys in protocol.md for the connected device.
class DeviceSettingsScreen extends StatefulWidget {
  const DeviceSettingsScreen({super.key});
  @override
  State<DeviceSettingsScreen> createState() => _DeviceSettingsScreenState();
}

class _DeviceSettingsScreenState extends State<DeviceSettingsScreen> {
  static const keys = [
    'name', 'units', 'brightness', 'auto_dim', 'link_group', 'alerts', 'shift', 'log', 'mgauge_compat', 'role'
  ];
  final Map<String, dynamic> _v = {};
  final Set<String> _unsupported = {};
  final Set<String> _changed = {};
  bool _loading = true;
  String? _err;

  @override
  void initState() {
    super.initState();
    _load();
  }

  Future<void> _load() async {
    final s = context.read<DeviceManager>().session;
    if (s == null) return;
    for (final k in keys) {
      try {
        _v[k] = await s.get(k);
      } on HaloCmdException catch (e) {
        if (e.status == CmdStatus.notFound || e.status == CmdStatus.unknownOp) _unsupported.add(k);
      } catch (e) {
        _err = e.toString();
      }
    }
    if (mounted) setState(() => _loading = false);
  }

  void _set(String k, dynamic v) => setState(() {
        _v[k] = v;
        _changed.add(k);
      });

  Future<void> _save() async {
    final dm = context.read<DeviceManager>();
    final s = dm.session;
    if (s == null) return;
    try {
      for (final k in _changed.toList()) {
        await s.set(k, _v[k]);
      }
      _changed.clear();
      if (_v.containsKey('name')) await dm.refreshInfo();
      if (mounted) {
        ScaffoldMessenger.of(context).showSnackBar(const SnackBar(content: Text('Settings saved on device')));
      }
    } catch (e) {
      if (mounted) ScaffoldMessenger.of(context).showSnackBar(SnackBar(content: Text('Save failed: $e')));
    }
    setState(() {});
  }

  bool _has(String k) => !_unsupported.contains(k) && _v.containsKey(k);

  @override
  Widget build(BuildContext context) {
    final info = context.watch<DeviceManager>().info;
    return Scaffold(
      appBar: AppBar(title: Text(info?.name ?? 'Device settings'), actions: [
        TextButton(onPressed: _changed.isEmpty ? null : _save, child: const Text('Save')),
      ]),
      body: _loading
          ? const Center(child: CircularProgressIndicator())
          : ListView(padding: const EdgeInsets.only(bottom: 32), children: [
              if (_err != null)
                Padding(padding: const EdgeInsets.all(16), child: Text(_err!, style: const TextStyle(color: HaloColors.crit))),
              if (_has('name')) ...[
                const SectionLabel('Name'),
                _pad(TextFormField(
                  initialValue: _v['name']?.toString() ?? '',
                  maxLength: 16, // HELLO carries a 16-byte name
                  onChanged: (t) => _set('name', t),
                )),
              ],
              if (_has('units')) ...[
                const SectionLabel('Units on this gauge'),
                _units(),
              ],
              if (_has('brightness')) ...[
                const SectionLabel('Display'),
                _pad(Row(children: [
                  const Icon(Icons.brightness_low, color: HaloColors.sub),
                  Expanded(
                    child: Slider(
                      value: ((_v['brightness'] as num?) ?? 200).toDouble().clamp(0, 255),
                      max: 255,
                      onChanged: (x) => _set('brightness', x.round()),
                    ),
                  ),
                  const Icon(Icons.brightness_high, color: HaloColors.sub),
                ])),
                if (_has('auto_dim'))
                  SwitchListTile(
                    title: const Text('Auto-dim at night'),
                    value: _v['auto_dim'] == true,
                    onChanged: (x) => _set('auto_dim', x),
                  ),
              ],
              if (_has('link_group')) ...[
                const SectionLabel('Linked pages'),
                _pad(DropdownButtonFormField<int>(
                  initialValue: ((_v['link_group'] as num?) ?? 0).toInt().clamp(0, 8),
                  items: [
                    const DropdownMenuItem(value: 0, child: Text('Independent')),
                    for (var g = 1; g <= 8; g++) DropdownMenuItem(value: g, child: Text('Group $g')),
                  ],
                  onChanged: (x) => _set('link_group', x),
                )),
              ],
              if (_has('role')) ...[
                const SectionLabel('Role'),
                _pad(SegmentedButton<String>(
                  segments: const [
                    ButtonSegment(value: 'auto', label: Text('Auto')),
                    ButtonSegment(value: 'leader', label: Text('Leader')),
                    ButtonSegment(value: 'follower', label: Text('Follower')),
                  ],
                  selected: {_v['role']?.toString() ?? 'auto'},
                  onSelectionChanged: (x) => _set('role', x.first),
                )),
              ],
              if (_has('shift')) ...[
                const SectionLabel('Shift light (rpm per stage)'),
                _shift(),
              ],
              if (_has('alerts')) ...[
                SectionLabel('Alerts (°C, kPa; crit < warn = low limit)',
                    trailing: IconButton(icon: const Icon(Icons.add, color: HaloColors.accent), onPressed: _addAlert)),
                ..._alerts(),
              ],
              if (_has('log')) ...[
                const SectionLabel('Logging'),
                _log(),
              ],
              if (_has('mgauge_compat'))
                SwitchListTile(
                  title: const Text('M-Gauge compatibility'),
                  subtitle: const Text('Keep sending MaxxECU frames for stock M-Gauges'),
                  value: _v['mgauge_compat'] == true,
                  onChanged: (x) => _set('mgauge_compat', x),
                ),
              if (_unsupported.isNotEmpty)
                Padding(
                  padding: const EdgeInsets.all(20),
                  child: Text('Not supported by this device: ${_unsupported.join(', ')}',
                      style: const TextStyle(color: HaloColors.sub, fontSize: 12)),
                ),
            ]),
    );
  }

  Widget _pad(Widget w) => Padding(padding: const EdgeInsets.symmetric(horizontal: 20, vertical: 4), child: w);

  Widget _units() {
    final u = DisplayUnits.fromJson((_v['units'] as Map?)?.cast<String, dynamic>());
    Widget seg<T extends Enum>(List<T> vs, T cur, String Function(T) lbl, DisplayUnits Function(T) f) => _pad(
          SegmentedButton<T>(
            segments: [for (final v in vs) ButtonSegment(value: v, label: Text(lbl(v)))],
            selected: {cur},
            showSelectedIcon: false,
            onSelectionChanged: (x) => _set('units', f(x.first).toJson()),
          ),
        );
    return Column(children: [
      seg(PressureUnit.values, u.pressure, (v) => v.name == 'kpa' ? 'kPa' : v.name, (v) => u.copyWith(pressure: v)),
      seg(TempUnit.values, u.temp, (v) => v == TempUnit.f ? '°F' : '°C', (v) => u.copyWith(temp: v)),
      seg(SpeedUnit.values, u.speed, (v) => v == SpeedUnit.mph ? 'mph' : 'km/h', (v) => u.copyWith(speed: v)),
    ]);
  }

  Widget _shift() {
    final rpm = ((_v['shift'] as Map?)?['rpm'] as List?)?.cast<num>().toList() ?? [5800, 6000, 6200, 6400];
    const colors = [HaloColors.ok, HaloColors.warn, HaloColors.crit, HaloColors.crit];
    return Column(children: [
      for (var i = 0; i < rpm.length; i++)
        _pad(Row(children: [
          Container(width: 12, height: 12, decoration: BoxDecoration(color: colors[i.clamp(0, 3)], shape: BoxShape.circle)),
          const SizedBox(width: 10),
          SizedBox(width: 64, child: Text(i == 3 ? 'Flash' : 'Stage ${i + 1}')),
          Expanded(
            child: Slider(
              value: rpm[i].toDouble().clamp(3000, 8000),
              min: 3000,
              max: 8000,
              divisions: 100,
              onChanged: (x) {
                final n = List<num>.of(rpm);
                n[i] = x.round();
                _set('shift', {'rpm': n});
              },
            ),
          ),
          SizedBox(width: 48, child: Text('${rpm[i]}', textAlign: TextAlign.right)),
        ])),
    ]);
  }

  List<Map<String, dynamic>> get _alertList =>
      ((_v['alerts'] as List?) ?? []).map((e) => Map<String, dynamic>.from(e as Map)).toList();

  void _addAlert() {
    final l = _alertList..add({'ch': 'oil_temp', 'warn': 120, 'crit': 130});
    _set('alerts', l);
  }

  List<Widget> _alerts() {
    final l = _alertList;
    return [
      for (var i = 0; i < l.length; i++)
        Padding(
          key: ValueKey('alert$i${l[i]['ch']}'),
          padding: const EdgeInsets.fromLTRB(20, 4, 8, 4),
          child: Row(children: [
            Expanded(
              flex: 5,
              child: DropdownButton<String>(
                isExpanded: true,
                value: Channels.byKey.containsKey(l[i]['ch']) ? l[i]['ch'] as String : null,
                items: [for (final c in Channels.all) DropdownMenuItem(value: c.key, child: Text(c.name))],
                onChanged: (v) {
                  l[i]['ch'] = v;
                  _set('alerts', l);
                },
              ),
            ),
            const SizedBox(width: 8),
            Expanded(flex: 3, child: _num('Warn', l[i]['warn'], (v) {
              l[i]['warn'] = v;
              _set('alerts', l);
            })),
            const SizedBox(width: 8),
            Expanded(flex: 3, child: _num('Crit', l[i]['crit'], (v) {
              l[i]['crit'] = v;
              _set('alerts', l);
            })),
            IconButton(
              icon: const Icon(Icons.delete_outline, color: HaloColors.sub),
              onPressed: () {
                l.removeAt(i);
                _set('alerts', l);
              },
            ),
          ]),
        ),
    ];
  }

  Widget _num(String label, Object? v, ValueChanged<num?> on) => TextFormField(
        initialValue: v?.toString() ?? '',
        decoration: InputDecoration(labelText: label),
        keyboardType: const TextInputType.numberWithOptions(decimal: true, signed: true),
        onChanged: (s) => on(num.tryParse(s)),
      );

  Widget _log() {
    final m = Map<String, dynamic>.from((_v['log'] as Map?) ?? {'hz': 20, 'auto': true, 'pre_s': 10});
    return Column(children: [
      _pad(Row(children: [
        const SizedBox(width: 90, child: Text('Rate')),
        Expanded(
          child: SegmentedButton<int>(
            segments: const [
              ButtonSegment(value: 5, label: Text('5 Hz')),
              ButtonSegment(value: 10, label: Text('10 Hz')),
              ButtonSegment(value: 20, label: Text('20 Hz')),
              ButtonSegment(value: 50, label: Text('50 Hz')),
            ],
            selected: {(m['hz'] as num?)?.toInt() ?? 20},
            showSelectedIcon: false,
            onSelectionChanged: (x) => _set('log', {...m, 'hz': x.first}),
          ),
        ),
      ])),
      SwitchListTile(
        title: const Text('Start automatically'),
        value: m['auto'] == true,
        onChanged: (x) => _set('log', {...m, 'auto': x}),
      ),
      _pad(Row(children: [
        const SizedBox(width: 90, child: Text('Pre-trigger')),
        Expanded(
          child: Slider(
            value: ((m['pre_s'] as num?) ?? 10).toDouble().clamp(0, 60),
            max: 60,
            divisions: 12,
            onChanged: (x) => _set('log', {...m, 'pre_s': x.round()}),
          ),
        ),
        SizedBox(width: 40, child: Text('${m['pre_s']} s')),
      ])),
    ]);
  }
}
