import type { ReactNode } from 'react';
import { StyleSheet } from 'react-native';
import { colors } from '../theme';

export interface HoldButtonProps {
  /** Return false to refuse the press (e.g. conflicting direction). */
  onStart: () => boolean;
  onEnd: () => void;
  disabled?: boolean;
  label: string;
  /** Colours the pressed state: green for up, orange for down. */
  dir: 'up' | 'down';
  /** Fill the free space in a row. */
  grow?: boolean;
  children: ReactNode;
}

export const holdStyles = StyleSheet.create({
  hold: {
    flexDirection: 'row',
    alignItems: 'center',
    justifyContent: 'center',
    gap: 6,
    minWidth: 52,
    minHeight: 44,
    paddingVertical: 8,
    paddingHorizontal: 12,
    borderRadius: 10,
    borderWidth: 1,
    borderColor: colors.line,
    backgroundColor: colors.panel,
  },
  activeUp: { backgroundColor: colors.upActive, borderColor: colors.up },
  activeDown: { backgroundColor: colors.downActive, borderColor: colors.down },
  disabled: { opacity: 0.4 },
});
