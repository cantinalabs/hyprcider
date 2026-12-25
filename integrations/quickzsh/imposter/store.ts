// values shared by every surface
import { useEffect, useState } from "quickzsh";

export interface Store<T> {
  get(): T;
  set(next: T | ((now: T) => T)): void;
  watch(listener: (now: T) => void): () => void;
}

export function store<T>(value: T): Store<T> {
  const listeners = new Set<(now: T) => void>();
  return {
    get: () => value,
    set(next) {
      const now = typeof next === "function" ? (next as (now: T) => T)(value) : next;
      if (Object.is(now, value)) return;
      value = now;
      for (const listener of [...listeners]) listener(now);
    },
    watch(listener) {
      listeners.add(listener);
      return () => void listeners.delete(listener);
    },
  };
}

export function useStore<T>(source: Store<T>): T {
  const [now, setNow] = useState(() => ({ value: source.get() }));
  useEffect(() => {
    setNow({ value: source.get() });
    return source.watch((value) => setNow({ value }));
  }, []);
  return now.value;
}
