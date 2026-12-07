import 'package:flutter_test/flutter_test.dart';
import 'ui/harness.dart';
void main() {
  test('dm', () async {
    TestWidgetsFlutterBinding.ensureInitialized();
    final s = await testServices();
    await Future<void>.delayed(Duration.zero);
    final d = s.devices.devices.firstWhere((d) => d.demo && d.advert.idHex == 'DE0001');
    await s.devices.connect(d);
    print('connected ${s.devices.session != null}');
    final sw = Stopwatch()..start();
    await s.devices.disconnect();
    print('disc ${sw.elapsedMilliseconds}');
  });
}
