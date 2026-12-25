/** @jsxImportSource quickzsh */
// impastos modern widgets on the desktop
import { Box, Column, Icon, Row, Spacer, Stack, Surface, useAudio, useBattery, useClock, useSystemStats, type Child, type VNode } from "quickzsh";
import type { HyprciderMonitor } from "../hyprcider/index";
import { batteryIcon, Cover, Hours, Month, Progress, speakerIcon, TimerFigure, TimerRing, Transport, useHistory } from "./cards";
import { clockText } from "./logic";
import { TaskList } from "./panels";
import { useSettings, type WidgetName } from "./settings";
import { useStore } from "./store";
import { github, setVolume, timer, toggleMute, track, weather } from "./system";
import { GITHUB, useTheme, WIDGET } from "./theme";
import { Gauge, Say, Spark, tint } from "./ui";

const UNIT = 2 * WIDGET.cell + WIDGET.gutter;
const size = (units: number) => units * UNIT + (units - 1) * WIDGET.gutter;
export const SHAPES: Record<WidgetName, [columns: number, rows: number]> = {
  clock: [2, 1],
  calendar: [2, 2],
  weather: [2, 1],
  media: [2, 1],
  stats: [2, 1],
  github: [2, 1],
  battery: [1, 1],
  volume: [1, 1],
  timer: [1, 1],
  tasks: [2, 1],
};

// two columns from the right and more to the left when they are full
export function arrange(names: WidgetName[], height: number): { name: WidgetName; right: number; top: number }[] {
  const step = UNIT + WIDGET.gutter;
  const most = Math.max(1, Math.floor((height + WIDGET.gutter) / step));
  const out: { name: WidgetName; right: number; top: number }[] = [];
  let [pair, row, half] = [0, 0, -1];
  for (const name of names) {
    const [columns, rows] = SHAPES[name];
    const beside = columns === 1 && half >= 0;
    if (!beside && row > 0 && row + rows > most) [pair, row, half] = [pair + 1, 0, -1];
    const line = beside ? half : row;
    // the first of two small ones is on the left
    out.push({ name, right: pair * 2 * step + (columns === 1 && !beside ? step : 0), top: line * step });
    if (beside) half = -1;
    else {
      half = columns === 1 ? row : -1;
      row += rows;
    }
  }
  return out;
}

function Face({ mark, label, reading, note, extra, wide }: { mark: Child; label: string; reading: Child; note?: string; extra?: Child; wide?: boolean }) {
  const pad = wide ? 22 : 18;
  return (
    <Column width={size(wide ? 2 : 1)} height={UNIT} padding={pad} align="stretch">
      <Row height={40} align="start">
        <Stack width={40} height={40}>{mark}</Stack>
        <Spacer flex={1} />
        <Say size={11} weight="semibold" muted maxWidth={wide ? 260 : 96}>{label}</Say>
      </Row>
      <Spacer flex={1} />
      <Row align="end">
        <Column gap={2} flex={1}>
          {typeof reading === "string" ? <Say size={30} weight="semibold">{reading}</Say> : reading}
          {note !== undefined && <Say size={11} muted>{note}</Say>}
        </Column>
        {extra}
      </Row>
    </Column>
  );
}

const Mark = ({ name }: { name: string }) => {
  const t = useTheme();
  return <Icon name={name} size={24} color={t.ink} />;
};

const WIDGETS: Record<WidgetName, () => VNode | null> = {
  clock() {
    const { clock24 } = useSettings();
    const { now } = useClock(1000);
    return <Face wide mark={<Mark name="clock.fill" />} label={now.toLocaleDateString("en-GB", { weekday: "long" })} reading={clockText(now, clock24)} note={now.toLocaleDateString("en-GB", { day: "numeric", month: "long", year: "numeric" })} />;
  },
  calendar: () => <Column height={size(2)} justify="center" paddingX={22}><Month width={size(2) - 44} row={48} /></Column>,
  weather() {
    const now = useStore(weather);
    return <Face wide mark={<Mark name={now?.symbol ?? "cloud.fill"} />} label={now?.place ?? "Weather"} reading={now ? `${now.temperature}°` : "--°"} note={now?.description ?? "No forecast"} extra={<Hours count={3} gap={10} />} />;
  },
  media() {
    const now = useStore(track);
    return (
      <Column height={UNIT} padding={22} gap={18} align="stretch" justify="center">
        <Row gap={14} align="center">
          <Cover src={now?.cover ?? ""} size={62} />
          <Column gap={3} flex={1}>
            <Say size={14} weight="semibold">{now?.title ?? "Nothing playing"}</Say>
            <Say size={11} muted>{now?.artist ?? "Music and Spotify show here"}</Say>
          </Column>
          <Transport size={30} />
        </Row>
        <Progress width={size(2) - 44} />
      </Column>
    );
  },
  stats() {
    const { cpu, memoryPercent } = useSystemStats();
    const { cpu: past } = useHistory();
    return <Face wide mark={<Mark name="cpu" />} label="System" reading={`${Math.round(cpu)}%`} note={`Memory ${Math.round(memoryPercent)}%`} extra={<Spark values={past} width={170} height={44} />} />;
  },
  battery() {
    const t = useTheme();
    const { percent, charging, pluggedIn, hasBattery } = useBattery();
    const color = charging ? t.green : percent <= 20 ? t.red : undefined;
    return <Face mark={<Gauge size={40} value={hasBattery ? percent / 100 : 0} color={color} icon={batteryIcon(percent, charging)} />} label="Battery" reading={hasBattery ? `${percent}%` : "—"} note={!hasBattery ? "No battery" : charging ? "Charging" : pluggedIn ? "Plugged in" : "On battery"} />;
  },
  volume() {
    const { volume, muted } = useAudio();
    return (
      <Box onClick={toggleMute} onScroll={(delta) => setVolume(volume + Math.sign(delta) * 2)}>
        <Face mark={<Gauge size={40} value={muted ? 0 : volume / 100} icon={speakerIcon(volume, muted)} />} label="Volume" reading={muted ? "Muted" : `${Math.round(volume)}%`} />
      </Box>
    );
  },
  timer() {
    const now = useStore(timer);
    return <Face mark={<TimerRing size={36} />} label="Timer" reading={<TimerFigure size={30} />} note={now ? now.label || (now.end ? "Counting down" : "Held") : "No timer"} />;
  },
  tasks: () => (
    <Column padding={16} gap={6} align="stretch">
      <Box paddingX={8}><Say size={13} weight="semibold">Tasks</Say></Box>
      <TaskList height={UNIT - 54} />
    </Column>
  ),
  github() {
    const days = useStore(github);
    const weeks = Math.floor((size(2) - 32 + 4) / 22);
    // the last column ends today so it may not be full
    const shown = days.slice(-(weeks * 7 - ((7 - ((new Date().getDay() + 1) % 7 || 7)) % 7)));
    if (!days.length) return <Face wide mark={<Mark name="square.grid.3x3.fill" />} label="GitHub" reading="—" note="Set githubUser in imposter.json" />;
    return (
      <Row padding={16} gap={4}>
        {Array.from({ length: weeks }, (_, week) => (
          <Column key={week} gap={4}>
            {shown.slice(week * 7, week * 7 + 7).map((level, day) => <Box key={day} width={18} height={18.5} radius={4} background={GITHUB[level]} />)}
          </Column>
        ))}
      </Row>
    );
  },
};

export function Desktop({ monitor }: { monitor: HyprciderMonitor }) {
  const t = useTheme();
  const { widgets, surface } = useSettings();
  const area = monitor.workArea;
  const top = WIDGET.margin;
  const height = area.height - 2 * WIDGET.margin;
  const glass = surface === "glass";
  return arrange(widgets, height).map(({ name, right, top: y }) => {
    const [columns, rows] = SHAPES[name];
    const View = WIDGETS[name];
    return (
      <Surface
        key={name}
        id={`imposter-widget-${name}`}
        screen="primary"
        x={area.x + area.width - WIDGET.margin - right - size(columns)}
        y={area.y + top + y}
        width={size(columns)}
        height={size(rows)}
        radius={WIDGET.radius}
        level="desktop"
        background={glass ? tint(t.island, 0.55) : t.island}
        blur={glass ? "hud" : undefined}
        borderColor={glass ? "#ffffff24" : t.rim}
        borderWidth={1}
      >
        <View />
      </Surface>
    );
  });
}
