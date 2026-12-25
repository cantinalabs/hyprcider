/** @jsxImportSource quickzsh */
// the capsules beside the island
import { Box, Circle, Icon, Row, Stack, useAudio, useBattery, useNetwork, useSystemStats, type Child, type VNode } from "quickzsh";
import { useHyprcider, type HyprciderMonitor } from "../hyprcider/index";
import { batteryIcon, networkIcon, speakerIcon, TimerFigure, useAttention } from "./cards";
import { workspaceSign } from "./logic";
import { workspacesFor } from "./panels";
import { useSettings, type ChipName } from "./settings";
import { toggle, type CardName } from "./state";
import { useStore } from "./store";
import { bluetooth, setVolume, timer, toggleMute, weather, wifi } from "./system";
import { GAP, useTheme } from "./theme";
import { Say, tint } from "./ui";

function Capsule({ children, size, bare, width, padding = 0, gap = 0, onClick }: { children: Child; size: number; bare: boolean; width?: number; padding?: number; gap?: number; onClick?: () => void }) {
  const t = useTheme();
  return (
    <Row height={size} width={width} paddingX={padding} gap={gap} align="center" justify="center" radius={size / 2} background={bare ? "#00000000" : t.island} hover={onClick && { background: t.raisedHover }} press={onClick && { scale: 0.94 }} onClick={onClick}>
      {children}
    </Row>
  );
}

const STRIP_PADDING = 8;
const WORDS = ["numbers", "roman", "kanji", "greek"];

function Workspaces({ monitor, size, bare }: { monitor: HyprciderMonitor; size: number; bare: boolean }) {
  const t = useTheme();
  const { workspaceStyle: style, workspaceCount } = useSettings();
  const { workspaces, dispatch } = useHyprcider();
  const shown = workspacesFor(workspaces, monitor.name, workspaceCount);
  const special = workspaces.find((entry) => entry.id === monitor.special);
  let turned = 0;
  if (!shown.length) return null;
  return (
    <Row
      height={size}
      paddingX={STRIP_PADDING}
      align="center"
      radius={size / 2}
      background={bare ? "#00000000" : t.island}
      onScroll={(delta) => {
        turned += delta;
        if (Math.abs(turned) < 24) return;
        void dispatch("workspace", turned > 0 ? "m-1" : "m+1");
        turned = 0;
      }}
    >
      {shown.map((entry) => {
        const color = entry.urgent ? t.red : entry.visible ? t.accent : entry.windows.length ? tint(t.ink, 0.55) : t.dim;
        const click = () => void dispatch("workspace", entry.name);
        if (WORDS.includes(style)) {
          return (
            <Stack key={entry.id} width={24} height={size} onClick={click}>
              <Box width={size - 8} height={size - 8} radius={size / 2 - 4} background={entry.visible ? t.accent : "#00000000"} />
              <Say size={11} weight="semibold" color={entry.visible ? t.accentText : color}>{style === "numbers" ? entry.label : workspaceSign(style, entry.id, entry.label)}</Say>
            </Stack>
          );
        }
        const [width, height] = style === "bars" ? [4, entry.visible ? 16 : entry.windows.length ? 11 : 7] : style === "rings" ? [11, 11] : [entry.visible ? 22 : 6, 6];
        return (
          <Stack key={entry.id} width={width + 8} height={size} spring="snappy" onClick={click}>
            {style === "rings" ? (
              <Circle size={9} width={11} height={11} stroke={color} strokeWidth={2} fill={entry.visible ? color : "#00000000"} />
            ) : (
              <Box width={width} height={height} radius={3} background={color} spring="snappy" />
            )}
          </Stack>
        );
      })}
      {special && (
        <Row height={size - 10} paddingX={8} radius={size / 2 - 5} align="center" background={tint(t.accent, 0.22)} borderColor={t.accent} borderWidth={1} enter="pop" exit="fade" onClick={() => void dispatch("togglespecialworkspace", special.name.replace(/^special:?/, ""))}>
          <Say size={10} weight="semibold" color={t.accent}>{special.label.replace(/^special:?/, "") || "Special"}</Say>
        </Row>
      )}
    </Row>
  );
}

function Chip({ name, size, icon, color, text, open, onScroll, onRightClick }: { name: CardName; size: number; icon: string; color?: string; text?: Child; open: (name: CardName) => void; onScroll?: (delta: number) => void; onRightClick?: () => void }) {
  const t = useTheme();
  return (
    <Row height={size - 6} paddingX={7} gap={5} radius={size / 2 - 3} align="center" background="#ffffff00" hover={{ background: t.raisedHover }} press={{ scale: 0.92 }} onClick={() => open(name)} onScroll={onScroll} onRightClick={onRightClick}>
      <Icon name={icon} size={12} weight="medium" color={color ?? t.ink} width={name === "battery" ? 24 : undefined} />
      {text}
    </Row>
  );
}

function Chips({ monitor, size, bare }: { monitor: string; size: number; bare: boolean }) {
  const t = useTheme();
  const { chips } = useSettings();
  const waiting = useAttention();
  const { connected, interfaceType } = useNetwork();
  const air = useStore(wifi);
  const blue = useStore(bluetooth);
  const { volume, muted } = useAudio();
  const { percent, charging, hasBattery } = useBattery();
  const { cpu } = useSystemStats();
  const now = useStore(weather);
  const running = useStore(timer);
  const open = (name: CardName) => toggle(name, monitor);
  const figure = (text: string, color?: string) => <Say size={11} weight="semibold" color={color}>{text}</Say>;
  const views: Record<ChipName, () => VNode | null> = {
    attention: () => <Chip key="attention" name="attention" size={size} icon={waiting ? "bell.badge.fill" : "bell.fill"} color={waiting ? t.accent : undefined} open={open} />,
    network: () => <Chip key="network" name="network" size={size} icon={networkIcon(connected || air.on, interfaceType)} color={connected ? undefined : t.muted} open={open} />,
    bluetooth: () => <Chip key="bluetooth" name="bluetooth" size={size} icon="dot.radiowaves.left.and.right" color={!blue.on ? t.muted : blue.devices.length ? t.accent : undefined} open={open} />,
    volume: () => <Chip key="volume" name="volume" size={size} icon={speakerIcon(volume, muted)} color={muted ? t.muted : undefined} open={open} onRightClick={toggleMute} onScroll={(delta) => setVolume(volume + Math.sign(delta) * 2)} />,
    battery: () => (hasBattery ? <Chip key="battery" name="battery" size={size} icon={batteryIcon(percent, charging)} color={charging ? t.green : percent <= 20 ? t.red : undefined} text={figure(`${percent}%`, percent <= 20 && !charging ? t.red : undefined)} open={open} /> : null),
    stats: () => <Chip key="stats" name="stats" size={size} icon="cpu" text={figure(`${Math.round(cpu)}%`)} open={open} />,
    weather: () => (now ? <Chip key="weather" name="weather" size={size} icon={now.symbol} text={figure(`${now.temperature}°`)} open={open} /> : null),
    timer: () => (running ? <Chip key="timer" name="timer" size={size} icon="timer" text={<TimerFigure size={11} />} open={open} /> : null),
  };
  return (
    <Capsule size={size} bare={bare} padding={5}>
      {chips.map((name) => views[name]?.())}
    </Capsule>
  );
}

export function LeftZone({ monitor, size, bare = false }: { monitor: HyprciderMonitor; size: number; bare?: boolean }) {
  const t = useTheme();
  return (
    <Row height={size} gap={bare ? 4 : GAP} align="center">
      <Workspaces monitor={monitor} size={size} bare={bare} />
      <Capsule size={size} bare={bare} width={size} onClick={() => toggle("overview", monitor.name)}><Icon name="square.grid.2x2.fill" size={11} color={t.ink} /></Capsule>
      <Capsule size={size} bare={bare} width={size} onClick={() => toggle("launcher", monitor.name)}><Icon name="magnifyingglass" size={11} weight="semibold" color={t.ink} /></Capsule>
    </Row>
  );
}

export const RightZone = ({ monitor, size, bare = false }: { monitor: HyprciderMonitor; size: number; bare?: boolean }) => <Chips monitor={monitor.name} size={size} bare={bare} />;
