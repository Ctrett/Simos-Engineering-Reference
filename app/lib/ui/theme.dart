import 'package:material_ui/material_ui.dart';

class HaloColors {
  static const black = Color(0xFF000000);
  static const surface = Color(0xFF0E1013);
  static const surface2 = Color(0xFF16191E);
  static const outline = Color(0xFF262A31);
  static const text = Color(0xFFFFFFFF);
  static const sub = Color(0xFF8A93A0);
  static const dim = Color(0xFF2A2F36);
  static const accent = Color(0xFF00AAFF);
  static const ok = Color(0xFF22D07A);
  static const warn = Color(0xFFFFAA00);
  static const crit = Color(0xFFFF2828);

  /// Layout theme colour names (layout.md) -> RGB. The spec names them but
  /// does not define values; these must match the gauge firmware.
  static const theme = <String, Color>{
    'text': text,
    'sub': sub,
    'dim': dim,
    'accent': accent,
    'ok': ok,
    'warn': warn,
    'crit': crit,
  };

  static Color parse(String? s, [Color fallback = text]) {
    if (s == null) return fallback;
    final t = theme[s];
    if (t != null) return t;
    final m = RegExp(r'^#([0-9a-fA-F]{6})$').firstMatch(s);
    if (m != null) return Color(0xFF000000 | int.parse(m.group(1)!, radix: 16));
    return fallback;
  }

  static String toHex(Color c) =>
      '#${(c.toARGB32() & 0xFFFFFF).toRadixString(16).padLeft(6, '0').toUpperCase()}';
}

const fontUi = 'Roboto';
const fontDigits = 'RobotoCondensed';

ThemeData haloTheme() {
  const scheme = ColorScheme.dark(
    primary: HaloColors.accent,
    onPrimary: Colors.black,
    secondary: HaloColors.accent,
    surface: HaloColors.black,
    onSurface: HaloColors.text,
    surfaceContainerLowest: HaloColors.black,
    surfaceContainerLow: HaloColors.surface,
    surfaceContainer: HaloColors.surface,
    surfaceContainerHigh: HaloColors.surface2,
    surfaceContainerHighest: HaloColors.surface2,
    outline: HaloColors.outline,
    outlineVariant: HaloColors.outline,
    error: HaloColors.crit,
  );
  final base = ThemeData(
    useMaterial3: true,
    brightness: Brightness.dark,
    colorScheme: scheme,
    fontFamily: fontUi,
    scaffoldBackgroundColor: HaloColors.black,
    canvasColor: HaloColors.black,
  );
  return base.copyWith(
    appBarTheme: const AppBarTheme(
      backgroundColor: HaloColors.black,
      surfaceTintColor: Colors.transparent,
      elevation: 0,
      centerTitle: false,
      titleTextStyle: TextStyle(
          fontFamily: fontUi, fontSize: 22, fontWeight: FontWeight.w600, color: HaloColors.text, letterSpacing: 0.2),
    ),
    navigationBarTheme: NavigationBarThemeData(
      backgroundColor: HaloColors.surface,
      indicatorColor: HaloColors.accent.withValues(alpha: 0.18),
      surfaceTintColor: Colors.transparent,
      height: 68,
      labelTextStyle: WidgetStateProperty.resolveWith((s) => TextStyle(
            fontFamily: fontUi,
            fontSize: 12,
            fontWeight: FontWeight.w500,
            color: s.contains(WidgetState.selected) ? HaloColors.accent : HaloColors.sub,
          )),
      iconTheme: WidgetStateProperty.resolveWith((s) => IconThemeData(
            color: s.contains(WidgetState.selected) ? HaloColors.accent : HaloColors.sub,
          )),
    ),
    cardTheme: const CardThemeData(
      color: HaloColors.surface,
      surfaceTintColor: Colors.transparent,
      elevation: 0,
      margin: EdgeInsets.zero,
      shape: RoundedRectangleBorder(
        borderRadius: BorderRadius.all(Radius.circular(18)),
        side: BorderSide(color: HaloColors.outline),
      ),
    ),
    dividerTheme: const DividerThemeData(color: HaloColors.outline, space: 1),
    listTileTheme: const ListTileThemeData(iconColor: HaloColors.sub),
    chipTheme: const ChipThemeData(
      backgroundColor: HaloColors.surface2,
      side: BorderSide(color: HaloColors.outline),
      labelStyle: TextStyle(fontFamily: fontUi, color: HaloColors.text, fontSize: 13),
    ),
    filledButtonTheme: FilledButtonThemeData(
      style: FilledButton.styleFrom(
        backgroundColor: HaloColors.accent,
        foregroundColor: Colors.black,
        shape: const StadiumBorder(),
        textStyle: const TextStyle(fontFamily: fontUi, fontWeight: FontWeight.w600),
      ),
    ),
    snackBarTheme: const SnackBarThemeData(
      backgroundColor: HaloColors.surface2,
      contentTextStyle: TextStyle(fontFamily: fontUi, color: HaloColors.text),
      behavior: SnackBarBehavior.floating,
    ),
    inputDecorationTheme: const InputDecorationTheme(
      filled: true,
      fillColor: HaloColors.surface2,
      border: OutlineInputBorder(
          borderRadius: BorderRadius.all(Radius.circular(12)), borderSide: BorderSide.none),
      isDense: true,
    ),
    sliderTheme: const SliderThemeData(
      activeTrackColor: HaloColors.accent,
      thumbColor: HaloColors.accent,
      inactiveTrackColor: HaloColors.dim,
    ),
  );
}

/// Section header used across screens.
class SectionLabel extends StatelessWidget {
  final String text;
  final Widget? trailing;
  const SectionLabel(this.text, {super.key, this.trailing});

  @override
  Widget build(BuildContext context) => Padding(
        padding: const EdgeInsets.fromLTRB(20, 20, 16, 8),
        child: Row(children: [
          Text(text.toUpperCase(),
              style: const TextStyle(
                  fontSize: 12, letterSpacing: 1.4, fontWeight: FontWeight.w600, color: HaloColors.sub)),
          const Spacer(),
          ?trailing,
        ]),
      );
}
