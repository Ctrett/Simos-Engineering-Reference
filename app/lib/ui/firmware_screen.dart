import 'dart:convert';
import 'dart:math' as math;
import 'dart:typed_data';

import 'package:crypto/crypto.dart' as crypto;
import 'package:file_picker/file_picker.dart';
import 'package:http/http.dart' as http;
import 'package:material_ui/material_ui.dart';
import 'package:provider/provider.dart';

import '../protocol/bytes.dart';
import '../protocol/packets.dart';
import '../state/device_manager.dart';
import 'theme.dart';

/// One image in a release manifest. architecture.md says the manifest has
/// "device kind, board, version, sha256, url" but no exact schema; this
/// accepts `{"images":[{...}]}`, a bare list, or one object.
class FirmwareImage {
  final String kind, board, version, sha256, url;
  FirmwareImage(this.kind, this.board, this.version, this.sha256, this.url);

  factory FirmwareImage.fromJson(Map<String, dynamic> j) => FirmwareImage(
        j['kind']?.toString() ?? '',
        j['board']?.toString() ?? '',
        j['version']?.toString() ?? '',
        (j['sha256']?.toString() ?? '').toLowerCase(),
        j['url']?.toString() ?? '',
      );

  static List<FirmwareImage> parseManifest(String body) {
    final j = jsonDecode(body);
    final list = j is List ? j : (j is Map && j['images'] is List ? j['images'] as List : [j]);
    return [for (final e in list) FirmwareImage.fromJson(Map<String, dynamic>.from(e as Map))];
  }
}

// TODO(halo): default to the GitHub releases manifest once the release
// workflow publishes one, e.g.
// https://github.com/<org>/<repo>/releases/latest/download/manifest.json
const defaultManifestUrl = '';

class FirmwareScreen extends StatefulWidget {
  const FirmwareScreen({super.key});
  @override
  State<FirmwareScreen> createState() => _FirmwareScreenState();
}

class _FirmwareScreenState extends State<FirmwareScreen> {
  final _url = TextEditingController(text: defaultManifestUrl);
  Uint8List? image;
  String? imageName;
  String? expectedSha;
  double? progress;
  String? status;
  bool busy = false;
  DateTime? _t0;

  Future<void> _pick() async {
    final files = await FilePicker.pickFiles(dialogTitle: 'Firmware image (.bin)');
    if (files.isEmpty) return;
    final f = files.first;
    final b = await f.readAsBytes();
    setState(() {
      image = b;
      imageName = f.name;
      expectedSha = null;
      status = null;
    });
  }

  Future<void> _fromManifest(DeviceInfo info) async {
    final url = _url.text.trim();
    if (url.isEmpty) return;
    setState(() {
      busy = true;
      status = 'Fetching manifest...';
    });
    try {
      final r = await http.get(Uri.parse(url));
      if (r.statusCode != 200) throw StateError('HTTP ${r.statusCode}');
      final imgs = FirmwareImage.parseManifest(r.body);
      final m = imgs.where((i) => i.kind == info.kind && (i.board.isEmpty || i.board == info.board)).toList();
      if (m.isEmpty) throw StateError('No image for ${info.kind}/${info.board} in manifest');
      final img = m.first;
      setState(() => status = 'Downloading ${img.version}...');
      final b = await http.get(Uri.parse(Uri.parse(url).resolve(img.url).toString()));
      if (b.statusCode != 200) throw StateError('HTTP ${b.statusCode}');
      final sha = hex(crypto.sha256.convert(b.bodyBytes).bytes);
      if (img.sha256.isNotEmpty && sha != img.sha256) throw StateError('sha256 does not match manifest');
      setState(() {
        image = b.bodyBytes;
        imageName = '${img.kind}-${img.board}-${img.version}.bin';
        expectedSha = img.sha256;
        status = 'Ready: ${img.version}';
      });
    } catch (e) {
      setState(() => status = 'Manifest failed: $e');
    }
    setState(() => busy = false);
  }

  void _testImage() {
    final r = math.Random(7);
    final b = Uint8List(320 * 1024);
    for (var i = 0; i < b.length; i++) {
      b[i] = r.nextInt(256);
    }
    b[0] = 0xE9; // ESP image magic, for show
    setState(() {
      image = b;
      imageName = 'demo-test-image.bin';
      expectedSha = null;
      status = null;
    });
  }

  Future<void> _install(DeviceManager dm) async {
    final s = dm.session, img = image;
    if (s == null || img == null) return;
    setState(() {
      busy = true;
      progress = 0;
      status = 'Starting update...';
      _t0 = DateTime.now();
    });
    try {
      await s.ota(img, onProgress: (d, t) {
        final secs = DateTime.now().difference(_t0!).inMilliseconds / 1000;
        setState(() {
          progress = t == 0 ? 1 : d / t;
          status = 'Sending ${(d / 1024).toStringAsFixed(0)} / ${(t / 1024).toStringAsFixed(0)} KB'
              '${secs > 0.5 ? ' · ${(d / 1024 / secs).toStringAsFixed(0)} KB/s' : ''}';
        });
      });
      setState(() => status = 'Verified. Device is rebooting into the new image.');
      await Future<void>.delayed(const Duration(milliseconds: 600));
      try {
        await dm.refreshInfo();
      } catch (_) {}
    } catch (e) {
      setState(() => status = 'Update failed: $e');
    }
    setState(() => busy = false);
  }

  @override
  Widget build(BuildContext context) {
    final dm = context.watch<DeviceManager>();
    final info = dm.info;
    return Scaffold(
      appBar: AppBar(title: const Text('Firmware')),
      body: info == null
          ? const Center(child: Text('Connect a device first', style: TextStyle(color: HaloColors.sub)))
          : ListView(padding: const EdgeInsets.all(16), children: [
              Card(
                child: Padding(
                  padding: const EdgeInsets.all(16),
                  child: Row(children: [
                    const Icon(Icons.memory, color: HaloColors.accent, size: 32),
                    const SizedBox(width: 16),
                    Expanded(
                      child: Column(crossAxisAlignment: CrossAxisAlignment.start, children: [
                        Text(info.name, style: const TextStyle(fontSize: 18, fontWeight: FontWeight.w600)),
                        Text('${info.kind} · ${info.board}', style: const TextStyle(color: HaloColors.sub)),
                      ]),
                    ),
                    Column(crossAxisAlignment: CrossAxisAlignment.end, children: [
                      const Text('INSTALLED', style: TextStyle(fontSize: 10, color: HaloColors.sub, letterSpacing: 1.2)),
                      Text(info.fw, style: const TextStyle(fontFamily: fontDigits, fontSize: 22)),
                    ]),
                  ]),
                ),
              ),
              const SectionLabel('Image'),
              Row(children: [
                Expanded(
                  child: OutlinedButton.icon(
                      onPressed: busy ? null : _pick, icon: const Icon(Icons.folder_open), label: const Text('Pick .bin')),
                ),
                if (dm.connected?.demo ?? false) ...[
                  const SizedBox(width: 8),
                  Expanded(
                    child: OutlinedButton.icon(
                        onPressed: busy ? null : _testImage,
                        icon: const Icon(Icons.science_outlined),
                        label: const Text('Demo image')),
                  ),
                ],
              ]),
              const SizedBox(height: 12),
              TextField(
                controller: _url,
                decoration: InputDecoration(
                  labelText: 'Release manifest URL',
                  suffixIcon: IconButton(
                      icon: const Icon(Icons.cloud_download_outlined),
                      onPressed: busy ? null : () => _fromManifest(info)),
                ),
              ),
              if (image != null) ...[
                const SizedBox(height: 16),
                ListTile(
                  contentPadding: EdgeInsets.zero,
                  leading: const Icon(Icons.insert_drive_file_outlined),
                  title: Text(imageName ?? 'image'),
                  subtitle: Text(
                      '${(image!.length / 1024).toStringAsFixed(1)} KB · sha256 ${hex(crypto.sha256.convert(image!).bytes).substring(0, 16)}…',
                      style: const TextStyle(color: HaloColors.sub)),
                ),
              ],
              const SizedBox(height: 16),
              if (progress != null) ...[
                ClipRRect(
                  borderRadius: BorderRadius.circular(6),
                  child: LinearProgressIndicator(value: progress, minHeight: 10),
                ),
                const SizedBox(height: 8),
              ],
              if (status != null) Text(status!, style: const TextStyle(color: HaloColors.sub)),
              const SizedBox(height: 16),
              FilledButton.icon(
                onPressed: image == null || busy ? null : () => _install(dm),
                icon: const Icon(Icons.system_update_alt),
                label: const Text('Install update'),
              ),
              const SizedBox(height: 12),
              const Text(
                'The image is verified with sha256 on the device before it boots. If the new firmware fails to '
                'boot three times, the bootloader rolls back to the previous image. Keep the phone close and the '
                'ignition on.',
                style: TextStyle(color: HaloColors.sub, fontSize: 12, height: 1.4),
              ),
            ]),
    );
  }
}
