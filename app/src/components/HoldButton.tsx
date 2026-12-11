// Press-and-hold button for valve control on iOS and Android. Built on react-native-gesture-handler
// so two buttons can be held with two fingers (React Native's own touch system allows only one
// pressed control at a time). The valve closes when the finger lifts, the gesture is cancelled,
// the button is disabled, or it unmounts, so a valve can't get stuck open.
// HoldButton.web.tsx replaces this file in the web build.
import { useCallback, useEffect, useRef, useState } from 'react';
import { View } from 'react-native';
import * as Haptics from 'expo-haptics';
import { GestureDetector, useLongPressGesture } from 'react-native-gesture-handler';
import { holdStyles } from './holdStyles';
import type { HoldButtonProps } from './holdStyles';

export type { HoldButtonProps } from './holdStyles';

export function HoldButton({ onStart, onEnd, disabled, label, dir, grow, children }: HoldButtonProps) {
  const [active, setActive] = useState(false);
  const activeRef = useRef(false);
  const handlers = useRef({ onStart, onEnd });
  handlers.current = { onStart, onEnd };

  const start = useCallback(() => {
    if (activeRef.current) return;
    if (!handlers.current.onStart()) return;
    activeRef.current = true;
    setActive(true);
    Haptics.impactAsync(Haptics.ImpactFeedbackStyle.Light).catch(() => {});
  }, []);

  const end = useCallback(() => {
    if (!activeRef.current) return;
    activeRef.current = false;
    setActive(false);
    handlers.current.onEnd();
  }, []);

  useEffect(() => {
    if (disabled) end();
  }, [disabled, end]);
  useEffect(() => end, [end]);

  const gesture = useLongPressGesture({
    minDuration: 0,
    maxDistance: 100000,
    shouldCancelWhenOutside: false,
    enabled: !disabled,
    runOnJS: true,
    disableReanimated: true,
    onBegin: () => start(),
    onFinalize: () => end(),
  });

  return (
    <GestureDetector gesture={gesture}>
      <View
        accessible
        role="button"
        aria-label={label}
        aria-pressed={active}
        aria-disabled={disabled}
        style={[holdStyles.hold, active && (dir === 'up' ? holdStyles.activeUp : holdStyles.activeDown), disabled && holdStyles.disabled, grow && { flex: 1 }]}
      >
        {children}
      </View>
    </GestureDetector>
  );
}
