import { View } from 'react-native';
import type { StyleProp, ViewStyle } from 'react-native';
import Svg, { Defs, LinearGradient, Path, Rect, Stop } from 'react-native-svg';
import { colors } from '../theme';

export function Arrow({ up, color = colors.text, size = 18 }: { up?: boolean; color?: string; size?: number }) {
  return (
    <View style={up ? undefined : { transform: [{ rotate: '180deg' }] }} aria-hidden>
      <Svg viewBox="0 0 24 24" width={size} height={size}>
        <Path d="M12 5l7 8h-4.5v6h-5v-6H5z" fill={color} />
      </Svg>
    </View>
  );
}

export function BrandMark({ size = 34 }: { size?: number }) {
  return (
    <View
      aria-hidden
      style={{
        width: size,
        height: size,
        borderRadius: 10,
        overflow: 'hidden',
        shadowColor: colors.accent,
        shadowOpacity: 0.35,
        shadowRadius: 12,
      }}
    >
      <Svg width={size} height={size} viewBox="0 0 34 34">
        <Defs>
          <LinearGradient id="bm" x1="0" y1="0" x2="1" y2="1">
            <Stop offset="0" stopColor={colors.accent} />
            <Stop offset="0.55" stopColor="#7a5cff" />
            <Stop offset="1" stopColor={colors.accent} />
          </LinearGradient>
        </Defs>
        <Rect x="0" y="0" width="34" height="34" rx="10" fill="url(#bm)" />
      </Svg>
    </View>
  );
}

export function CarOutline({ style }: { style?: StyleProp<ViewStyle> }) {
  return (
    <View style={style} aria-hidden>
      <Svg viewBox="0 0 120 220" width="100%" height="100%">
        <Rect x="22" y="10" width="76" height="200" rx="30" fill={colors.panel2} stroke={colors.line} strokeWidth="2" />
        <Rect x="32" y="52" width="56" height="34" rx="8" fill={colors.well} />
        <Rect x="32" y="140" width="56" height="26" rx="8" fill={colors.well} />
        <Rect x="10" y="36" width="14" height="34" rx="5" fill={colors.wheel} />
        <Rect x="96" y="36" width="14" height="34" rx="5" fill={colors.wheel} />
        <Rect x="10" y="150" width="14" height="34" rx="5" fill={colors.wheel} />
        <Rect x="96" y="150" width="14" height="34" rx="5" fill={colors.wheel} />
      </Svg>
    </View>
  );
}
