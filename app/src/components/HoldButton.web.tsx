// Press-and-hold button for valve control in the browser. A real <button> with pointer capture,
// so each finger or mouse button holds its own button. Releases on pointer up, cancel, lost
// capture, key up and blur, so a valve can't get stuck open because the pointer slid off.
import { useEffect, useRef, useState } from 'react';
import type { CSSProperties } from 'react';
import { colors } from '../theme';
import type { HoldButtonProps } from './holdStyles';

export type { HoldButtonProps } from './holdStyles';

const base: CSSProperties = {
  appearance: 'none',
  display: 'inline-flex',
  flexDirection: 'row',
  alignItems: 'center',
  justifyContent: 'center',
  gap: 6,
  minWidth: 52,
  minHeight: 44,
  padding: '8px 12px',
  borderRadius: 10,
  border: `1px solid ${colors.line}`,
  background: colors.panel,
  color: colors.text,
  font: 'inherit',
  fontWeight: 600,
  cursor: 'pointer',
  userSelect: 'none',
  WebkitUserSelect: 'none',
  touchAction: 'none',
  WebkitTouchCallout: 'none',
  WebkitTapHighlightColor: 'transparent',
  transition: 'background 0.1s, border-color 0.1s, box-shadow 0.1s',
  boxSizing: 'border-box',
} as CSSProperties;

export function HoldButton({ onStart, onEnd, disabled, label, dir, grow, children }: HoldButtonProps) {
  const [active, setActive] = useState(false);
  const [hover, setHover] = useState(false);
  const activeRef = useRef(false);
  const handlers = useRef({ onStart, onEnd });
  handlers.current = { onStart, onEnd };

  const start = () => {
    if (disabled || activeRef.current) return;
    if (!handlers.current.onStart()) return;
    activeRef.current = true;
    setActive(true);
  };
  const end = () => {
    if (!activeRef.current) return;
    activeRef.current = false;
    setActive(false);
    handlers.current.onEnd();
  };

  useEffect(() => {
    if (disabled) end();
  });
  useEffect(() => () => end(), []);

  const tint = dir === 'up' ? colors.up : colors.down;
  const css: CSSProperties = {
    ...base,
    ...(grow ? { flex: 1 } : null),
    ...(hover && !disabled ? { borderColor: tint } : null),
    ...(active
      ? {
          background: dir === 'up' ? colors.upActive : colors.downActive,
          borderColor: tint,
          boxShadow: `0 0 16px ${dir === 'up' ? 'rgba(61, 220, 151, 0.35)' : 'rgba(255, 138, 76, 0.35)'}`,
        }
      : null),
    ...(disabled ? { opacity: 0.4, cursor: 'not-allowed' } : null),
  };

  return (
    <button
      type="button"
      aria-label={label}
      aria-pressed={active}
      disabled={disabled}
      style={css}
      onPointerEnter={() => setHover(true)}
      onPointerLeave={() => setHover(false)}
      onPointerDown={(e) => {
        if (e.button !== 0) return;
        try {
          e.currentTarget.setPointerCapture(e.pointerId);
        } catch {
          // Capture is best-effort; pointerup/cancel still release.
        }
        start();
      }}
      onPointerUp={end}
      onPointerCancel={end}
      onLostPointerCapture={end}
      onKeyDown={(e) => {
        if ((e.key === ' ' || e.key === 'Enter') && !e.repeat) {
          e.preventDefault();
          start();
        }
      }}
      onKeyUp={(e) => {
        if (e.key === ' ' || e.key === 'Enter') end();
      }}
      onBlur={end}
      onContextMenu={(e) => e.preventDefault()}
    >
      {children}
    </button>
  );
}
