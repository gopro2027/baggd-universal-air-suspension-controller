'use client';

import { useRef, useState } from 'react';
import type { ReactNode } from 'react';

interface Props {
  /** Return false to refuse the press (e.g. conflicting direction). */
  onStart: () => boolean;
  onEnd: () => void;
  disabled?: boolean;
  className?: string;
  label: string;
  children: ReactNode;
}

/**
 * Press-and-hold button for valve control. Releases on pointer up, cancel, lost capture, and key
 * up, so a valve can't get stuck open because the pointer slid off the button.
 */
export function HoldButton({ onStart, onEnd, disabled, className, label, children }: Props) {
  const [active, setActive] = useState(false);
  const activeRef = useRef(false);

  const start = () => {
    if (disabled || activeRef.current) return;
    if (!onStart()) return;
    activeRef.current = true;
    setActive(true);
  };
  const end = () => {
    if (!activeRef.current) return;
    activeRef.current = false;
    setActive(false);
    onEnd();
  };

  return (
    <button
      type="button"
      aria-label={label}
      aria-pressed={active}
      disabled={disabled}
      className={`hold ${active ? 'is-active' : ''} ${className ?? ''}`}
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
