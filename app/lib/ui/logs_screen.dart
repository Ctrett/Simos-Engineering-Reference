import 'package:material_ui/material_ui.dart';
import 'package:provider/provider.dart';
import 'package:share_plus/share_plus.dart';

import '../protocol/packets.dart';
import '../state/device_manager.dart';
import '../state/stores.dart';
import 'log_viewer.dart';
import 'theme.dart';

class LogsScreen extends StatefulWidget {
  const LogsScreen({super.key});
  @override
  State<LogsScreen> createState() => _LogsScreenState();
}

class _LogsScreenState extends State<LogsScreen> {
  List<FileEntry>? _remote;
  String? _remoteFor;
  String? _err;
  final Map<String, double> _progress = {};

  Future<void> _list(DeviceManager dm) async {
    final s = dm.session;
    if (s == null) return;
    _remoteFor = dm.connected!.id;
    try {
      final l = await s.list('/logs');
      setState(() {
        _remote = l.where((e) => e.name.endsWith('.csv') && !e.name.endsWith('/')).toList()
          ..sort((a, b) => b.name.compareTo(a.name));
        _err = null;
      });
    } catch (e) {
      setState(() => _err = e.toString());
    }
  }

  Future<void> _download(DeviceManager dm, FileEntry e) async {
    final s = dm.session;
    if (s == null) return;
    final store = context.read<LogStore>();
    setState(() => _progress[e.name] = 0);
    try {
      final data = await s.readFile('/logs/${e.name}',
          size: e.size, onProgress: (d, t) => setState(() => _progress[e.name] = t == 0 ? 1 : d / t));
      final dev = dm.info?.id ?? 'device';
      final saved = await store.save(dev, e.name, data);
      if (mounted) {
        ScaffoldMessenger.of(context).showSnackBar(SnackBar(
          content: Text('Downloaded ${e.name} (${_size(data.length)}, crc32 ok)'),
          action: SnackBarAction(label: 'Open', onPressed: () => _open(saved)),
        ));
      }
    } catch (err) {
      if (mounted) {
        ScaffoldMessenger.of(context).showSnackBar(SnackBar(content: Text('Download failed: $err')));
      }
    }
    setState(() => _progress.remove(e.name));
  }

  void _open(LocalLog l) =>
      Navigator.of(context).push(MaterialPageRoute<void>(builder: (_) => LogViewerScreen(log: l)));

  @override
  Widget build(BuildContext context) {
    final dm = context.watch<DeviceManager>();
    final store = context.watch<LogStore>();
    if (dm.session != null && _remoteFor != dm.connected?.id) {
      _remoteFor = dm.connected?.id;
      Future.microtask(() => _list(dm));
    }
    if (dm.session == null && _remoteFor != null) {
      _remoteFor = null;
      _remote = null;
    }
    final dev = dm.info?.id ?? '';
    return Scaffold(
      appBar: AppBar(title: const Text('Logs'), actions: [
        if (dm.session != null)
          IconButton(tooltip: 'Refresh', onPressed: () => _list(dm), icon: const Icon(Icons.refresh)),
      ]),
      body: RefreshIndicator(
        onRefresh: () async {
          await store.load();
          await _list(dm);
        },
        child: ListView(padding: const EdgeInsets.only(bottom: 24), children: [
          if (dm.session != null) ...[
            SectionLabel('On ${dm.info?.name ?? 'device'}'),
            if (_err != null)
              Padding(
                  padding: const EdgeInsets.symmetric(horizontal: 20),
                  child: Text(_err!, style: const TextStyle(color: HaloColors.crit))),
            if (_remote == null && _err == null)
              const Padding(padding: EdgeInsets.all(16), child: Center(child: CircularProgressIndicator())),
            if (_remote != null)
              _card([
                if (_remote!.isEmpty)
                  const ListTile(title: Text('No logs on this device', style: TextStyle(color: HaloColors.sub))),
                for (final e in _remote!)
                  ListTile(
                    leading: const Icon(Icons.sd_card_outlined),
                    title: Text(_pretty(e.name)),
                    subtitle: _progress.containsKey(e.name)
                        ? Padding(
                            padding: const EdgeInsets.only(top: 6),
                            child: LinearProgressIndicator(value: _progress[e.name]),
                          )
                        : Text('${e.name} · ${_size(e.size)}', style: const TextStyle(color: HaloColors.sub)),
                    trailing: store.has(dev, e.name)
                        ? const Icon(Icons.download_done, color: HaloColors.ok)
                        : IconButton(
                            icon: const Icon(Icons.download, color: HaloColors.accent),
                            onPressed: _progress.containsKey(e.name) ? null : () => _download(dm, e),
                          ),
                    onTap: store.has(dev, e.name)
                        ? () => _open(store.logs.firstWhere((l) => l.device == dev && l.name == e.name))
                        : null,
                  ),
              ]),
          ],
          const SectionLabel('Downloaded'),
          if (store.logs.isEmpty)
            const Padding(
              padding: EdgeInsets.fromLTRB(20, 8, 20, 8),
              child: Text('No logs yet. Connect a leader gauge (try the demo gauge) and download one.',
                  style: TextStyle(color: HaloColors.sub)),
            )
          else
            _card([
              for (final l in store.logs)
                ListTile(
                  leading: const Icon(Icons.show_chart, color: HaloColors.accent),
                  title: Text(_pretty(l.name)),
                  subtitle: Text('${l.device} · ${_size(l.size)}', style: const TextStyle(color: HaloColors.sub)),
                  onTap: () => _open(l),
                  trailing: PopupMenuButton<String>(
                    onSelected: (v) async {
                      if (v == 'share') {
                        await SharePlus.instance.share(ShareParams(files: [XFile(l.file.path)], subject: l.name));
                      } else if (v == 'delete') {
                        await store.delete(l);
                      }
                    },
                    itemBuilder: (_) => const [
                      PopupMenuItem(value: 'share', child: Text('Share CSV')),
                      PopupMenuItem(value: 'delete', child: Text('Delete')),
                    ],
                  ),
                ),
            ]),
        ]),
      ),
    );
  }

  Widget _card(List<Widget> children) => Padding(
        padding: const EdgeInsets.symmetric(horizontal: 16),
        child: Card(child: Column(children: children)),
      );
}

String _size(int b) => b < 1024
    ? '$b B'
    : b < 1024 * 1024
        ? '${(b / 1024).toStringAsFixed(1)} KB'
        : '${(b / 1024 / 1024).toStringAsFixed(2)} MB';

/// `20261201_183012.csv` -> `2026-12-01 18:30:12`.
String _pretty(String name) {
  final m = RegExp(r'^(\d{4})(\d{2})(\d{2})_(\d{2})(\d{2})(\d{2})\.csv$').firstMatch(name);
  if (m == null) return name;
  return '${m[1]}-${m[2]}-${m[3]}  ${m[4]}:${m[5]}:${m[6]}';
}
