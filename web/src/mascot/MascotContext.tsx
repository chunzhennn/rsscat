import React, { createContext, useCallback, useContext, useEffect, useRef, useState } from 'react';
import { PET_LINES, type MascotMood, type MascotPackManifest } from './types';

interface MascotState {
  mood: MascotMood;
  message: string;
  pack: MascotPackManifest;
  petCount: number;
  say: (mood: MascotMood, message: string, durationMs?: number) => void;
  pet: () => void;
}

const MascotContext = createContext<MascotState | null>(null);

export const MascotProvider: React.FC<{ children: React.ReactNode }> = ({ children }) => {
  const [mood, setMood] = useState<MascotMood>('idle');
  const [message, setMessage] = useState<string>('人，今天写新 blog 了吗？发了文猫帮你推到群里！');
  const [pack, setPack] = useState<MascotPackManifest>({});
  const [petCount, setPetCount] = useState(0);
  const timerRef = useRef<number | null>(null);

  useEffect(() => {
    let active = true;
    fetch('/mascot/manifest.json')
      .then((res) => (res.ok ? res.json() : null))
      .then((data) => {
        if (active && data && typeof data === 'object') {
          setPack(data as MascotPackManifest);
        }
      })
      .catch(() => {
        // Default bundled Xiaodouni PNGs are used when manifest.json is absent.
      });
    return () => {
      active = false;
    };
  }, []);

  const say = useCallback((nextMood: MascotMood, nextMessage: string, durationMs?: number) => {
    if (timerRef.current !== null) {
      window.clearTimeout(timerRef.current);
      timerRef.current = null;
    }
    setMood(nextMood);
    setMessage(nextMessage);
    if (durationMs && durationMs > 0) {
      timerRef.current = window.setTimeout(() => {
        setMood('idle');
        setMessage('发了新文章，猫会第一时间推到群里叫大家来讨论~');
      }, durationMs);
    }
  }, []);

  const pet = useCallback(() => {
    setPetCount((prev) => {
      const next = prev + 1;
      const line = PET_LINES[next % PET_LINES.length];
      say('love', line, 4500);
      return next;
    });
  }, [say]);

  useEffect(() => {
    return () => {
      if (timerRef.current !== null) {
        window.clearTimeout(timerRef.current);
      }
    };
  }, []);

  return (
    <MascotContext.Provider value={{ mood, message, pack, petCount, say, pet }}>
      {children}
    </MascotContext.Provider>
  );
};

export function useMascot(): MascotState {
  const ctx = useContext(MascotContext);
  if (!ctx) {
    throw new Error('useMascot must be used inside MascotProvider');
  }
  return ctx;
}
