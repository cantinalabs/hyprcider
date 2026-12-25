// colours and sizes from impastos Theme.qml and Palettes.qml
import { existsSync, unlinkSync } from "node:fs";
import { tmpdir } from "node:os";
import { join } from "node:path";
import { useMemo } from "quickzsh";
import { useSettings } from "./settings";
import { store, useStore } from "./store";

export interface Palette {
  background: string;
  surface: string;
  surfaceHover: string;
  border: string;
  text: string;
  textMuted: string;
  accent: string;
  accentHover: string;
  accentText: string;
  red: string;
  green: string;
  yellow: string;
  blue: string;
}

const palette = (...c: string[]): Palette => {
  const names = ["background", "surface", "surfaceHover", "border", "text", "textMuted", "accent", "accentHover", "accentText", "red", "green", "yellow", "blue"];
  return Object.fromEntries(names.map((name, index) => [name, `#${c[index]}`])) as unknown as Palette;
};

const DEFAULT = palette("0c0c0c", "141414", "202020", "282828", "ffffff", "8e8e93", "0a84ff", "409cff", "ffffff", "ff453a", "32d74b", "ffd60a", "0a84ff");

export const PALETTES: { id: string; name: string; colors: Palette }[] = [
  { id: "adaptive", name: "Adaptive", colors: DEFAULT },
  { id: "catppuccin_mocha", name: "Catppuccin Mocha", colors: palette("1e1e2e", "181825", "313244", "45475a", "cdd6f4", "a6adc8", "89b4fa", "b4befe", "11111b", "f38ba8", "a6e3a1", "f9e2af", "89b4fa") },
  { id: "catppuccin_latte", name: "Catppuccin Latte", colors: palette("eff1f5", "e6e9ef", "ccd0da", "bcc0cc", "4c4f69", "6c6f85", "1e66f5", "04a5e5", "eff1f5", "d20f39", "40a02b", "df8e1d", "1e66f5") },
  { id: "tokyo_night", name: "Tokyo Night", colors: palette("1a1b26", "16161e", "24283b", "292e42", "c0caf5", "7982a9", "7aa2f7", "bb9af7", "15161e", "f7768e", "9ece6a", "e0af68", "7aa2f7") },
  { id: "gruvbox_dark", name: "Gruvbox Dark", colors: palette("282828", "1d2021", "3c3836", "504945", "ebdbb2", "a89984", "d79921", "fabd2f", "282828", "fb4934", "b8bb26", "fabd2f", "83a598") },
  { id: "nord", name: "Nord", colors: palette("2e3440", "242933", "3b4252", "434c5e", "eceff4", "d8dee9", "88c0d0", "81a1c1", "2e3440", "bf616a", "a3be8c", "ebcb8b", "81a1c1") },
  { id: "rose_pine", name: "Rosé Pine", colors: palette("191724", "1f1d2e", "26233a", "403d52", "e0def4", "908caa", "ebbcba", "f6c177", "191724", "eb6f92", "31748f", "f6c177", "9ccfd8") },
  { id: "cyberpunk", name: "Cyberpunk", colors: palette("0d0f18", "141726", "21253b", "ff007f", "e0f7fa", "00e5ff", "ff007f", "00e5ff", "ffffff", "ff1744", "00e676", "ffea00", "00e5ff") },
  { id: "bauhaus", name: "Bauhaus", colors: palette("1a1a1a", "242424", "333333", "444444", "f5f5f5", "999999", "e52521", "f5a623", "ffffff", "e52521", "2b82d9", "f5a623", "2b82d9") },
  { id: "crimson", name: "Crimson Moon", colors: palette("120a0d", "1c1015", "2d1822", "4a2133", "f7e1ea", "ad8394", "e63946", "ff4d6d", "ffffff", "e63946", "52b788", "ee9b00", "a2d2ff") },
];

type Rgb = [number, number, number];
export const hex = (rgb: number[]) => `#${rgb.map((n) => Math.max(0, Math.min(255, Math.round(n))).toString(16).padStart(2, "0")).join("")}`;
export const rgb = (color: string): Rgb => [1, 3, 5].map((at) => Number.parseInt(color.slice(at, at + 2), 16)) as Rgb;
export const alpha = (color: string, amount: number) => `${color.slice(0, 7)}${Math.round(amount * 255).toString(16).padStart(2, "0")}`;
const luminance = ([r, g, b]: Rgb) => (0.299 * r + 0.587 * g + 0.114 * b) / 255;
const saturation = (c: Rgb) => (Math.max(...c) ? (Math.max(...c) - Math.min(...c)) / Math.max(...c) : 0);

// splits the pixels by their widest channel until there are enough groups
export function swatches(pixels: Rgb[], count = 24): Rgb[] {
  const boxes = pixels.length ? [pixels] : [];
  const widest = (box: Rgb[]) => {
    const spans = [0, 1, 2].map((c) => {
      let low = 255;
      let high = 0;
      for (const p of box) {
        low = Math.min(low, p[c]!);
        high = Math.max(high, p[c]!);
      }
      return high - low;
    });
    const span = Math.max(...spans);
    return { span, channel: spans.indexOf(span) };
  };
  while (boxes.length < count) {
    let at = -1;
    let most = 0;
    boxes.forEach((box, index) => {
      const weight = box.length > 1 ? widest(box).span * Math.sqrt(box.length) : 0;
      if (weight > most) [at, most] = [index, weight];
    });
    if (at < 0) break;
    const { channel } = widest(boxes[at]!);
    const sorted = boxes[at]!.sort((a, b) => a[channel]! - b[channel]!);
    boxes.splice(at, 1, sorted.slice(0, sorted.length >> 1), sorted.slice(sorted.length >> 1));
  }
  return boxes.map((box) => [0, 1, 2].map((c) => box.reduce((sum, p) => sum + p[c]!, 0) / box.length) as Rgb);
}

// a saturated mid tone reads best at small sizes
export function pickAccent(colors: Rgb[]): Rgb {
  const best = (from: Rgb[], score: (c: Rgb) => number) => from.reduce((a, b) => (score(b) > score(a) ? b : a));
  const vibrant = colors.filter((c) => saturation(c) > 0.2 && luminance(c) > 0.2 && luminance(c) < 0.85);
  if (vibrant.length) return best(vibrant, (c) => saturation(c) * 2 + (1 - Math.abs(luminance(c) - 0.55)));
  const colorful = colors.filter((c) => saturation(c) > 0.1);
  return colorful.length ? best(colorful, saturation) : rgb(DEFAULT.accent);
}

export function paletteFrom(accent: Rgb): Palette {
  const [r, g, b] = accent;
  const background = [17 + r * 0.04, 19 + g * 0.04, 24 + b * 0.05];
  const add = (from: number[], ...by: number[]) => from.map((n, index) => n + by[index]!);
  const surface = add(background, 14, 14, 14);
  const surfaceHover = add(surface, 16, 16, 18);
  return {
    background: hex(background),
    surface: hex(surface),
    surfaceHover: hex(surfaceHover),
    border: hex(add(surfaceHover, 16, 16, 20)),
    text: "#eef2f7",
    textMuted: "#94a1b2",
    accent: hex(accent),
    accentHover: hex(accent.map((n) => n * 1.15 + 15)),
    accentText: luminance(accent) > 0.45 ? "#11111b" : "#ffffff",
    red: "#f38ba8",
    green: "#a6e3a1",
    yellow: "#f9e2af",
    blue: "#89b4fa",
  };
}

export function bmpPixels(data: Uint8Array): Rgb[] {
  const view = new DataView(data.buffer, data.byteOffset, data.byteLength);
  if (data.length < 54 || data[0] !== 0x42 || data[1] !== 0x4d) return [];
  const [start, width, height, bytes] = [view.getUint32(10, true), view.getInt32(18, true), Math.abs(view.getInt32(22, true)), view.getUint16(28, true) >> 3];
  if (bytes < 3) return [];
  const row = Math.ceil((width * bytes) / 4) * 4;
  const out: Rgb[] = [];
  for (let y = 0; y < height; y++) {
    for (let x = 0; x < width; x++) {
      const at = start + y * row + x * bytes;
      if (at + 2 < data.length) out.push([data[at + 2]!, data[at + 1]!, data[at]!]);
    }
  }
  return out;
}

const adaptive = store<Palette>(DEFAULT);

export async function adaptTo(wallpaper: string) {
  const small = join(tmpdir(), `imposter-${process.pid}.bmp`);
  const child = Bun.spawn(["sips", "-Z", "120", "-s", "format", "bmp", wallpaper, "--out", small], { stdout: "ignore", stderr: "ignore" });
  if ((await child.exited) !== 0 || !existsSync(small)) return; // sips says all is well for files it skips
  const pixels = bmpPixels(await Bun.file(small).bytes());
  unlinkSync(small);
  if (pixels.length) adaptive.set(paletteFrom(pickAccent(swatches(pixels))));
}

export type Theme = Palette & {
  id: string;
  font: string | undefined;
  island: string;
  raised: string; // cards inside the island
  raisedHover: string;
  rim: string;
  ink: string; // text on the black island
  muted: string;
  dim: string;
};

export function useTheme(): Theme {
  const { palette: id, font } = useSettings();
  const wall = useStore(adaptive);
  return useMemo(() => {
    const found = PALETTES.find((entry) => entry.id === id && id !== "adaptive");
    const colors = found?.colors ?? wall;
    // the island stays black with every palette so its text stays light
    const light = luminance(rgb(colors.text)) < 0.5;
    return {
      ...colors,
      id: found ? id : "adaptive",
      font: font || undefined,
      island: "#000000",
      raised: "#141414",
      raisedHover: "#1f1f1f",
      rim: "#262626",
      ink: light ? "#ffffff" : colors.text,
      muted: light ? "#8e8e93" : colors.textMuted,
      dim: "#4d4d4d",
    };
  }, [id, font, wall]);
}

export const TIMER = "#64d2ff";
export const GITHUB = ["#26292e", "#0e4429", "#006d32", "#26a641", "#39d353"];
export const capsule = (bar: number) => Math.max(18, Math.min(32, bar - 4)); // it fits in the menu bar
export const GAP = 8;
export const PADDING = 20;
export const CELL = { width: 140, height: 64, gutter: 12 };
export const WIDGET = { cell: 86, gutter: 18, radius: 22, margin: 18 };
// impasto moves for 380 ms with a cubic ease out
export const MORPH = { stiffness: 260, damping: 33 };
