// what the island shows
import { store } from "./store";

export const CARDS = ["attention", "network", "bluetooth", "volume", "battery", "stats", "weather", "calendar", "media", "timer"] as const;
export const PANELS = ["centre", "launcher", "overview", "session", "appearance", "tasks", "keys", ...CARDS] as const;
export type CardName = (typeof CARDS)[number];
export type PanelName = (typeof PANELS)[number];

export const panel = store<{ name: PanelName; monitor: string } | null>(null);
export const close = () => panel.set(null);
export const show = (name: PanelName, monitor: string) => panel.set({ name, monitor });
export const toggle = (name: PanelName, monitor: string) =>
  panel.set((now) => (now?.name === name && now.monitor === monitor ? null : { name, monitor }));

export interface Osd {
  icon: string;
  label: string;
  level: number;
}
export const osd = store<Osd | null>(null);
let fade: ReturnType<typeof setTimeout> | undefined;
export function flash(next: Osd) {
  osd.set(next);
  clearTimeout(fade);
  fade = setTimeout(() => osd.set(null), 1800);
}
