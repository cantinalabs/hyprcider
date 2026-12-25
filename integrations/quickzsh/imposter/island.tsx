/** @jsxImportSource quickzsh */
// one window per display with the island in the middle and the bar at its sides
import { Box, Column, Equalizer, Icon, Row, Spacer, Stack, Surface, useAudio, useClock, useEffect, useRef, useState, type VNode } from "quickzsh";
import { useHyprcider, useReservedEdges, type HyprciderMonitor } from "../hyprcider/index";
import { LeftZone, RightZone } from "./bar";
import { Cover, speakerIcon, TimerFigure, TimerRing, Transport } from "./cards";
import { clockText, type Stage } from "./logic";
import { panelFor, workspacesFor } from "./panels";
import { useSettings } from "./settings";
import { close, flash, osd, panel, toggle, type Osd } from "./state";
import { useStore } from "./store";
import { notices, timer, track, type Notice } from "./system";
import { capsule, GAP, MORPH, PADDING, useTheme } from "./theme";
import { Say } from "./ui";

interface View {
  key: string;
  width: number;
  height: number;
  radius: number;
  padding: number;
  view: VNode;
}

function useRest(size: number, notch: Stage["notch"]): Omit<View, "view"> & { music: boolean; timing: boolean } {
  const { clockSeconds, clockDate, clock24 } = useSettings();
  const music = useStore(track)?.playing ?? false;
  const timing = useStore(timer) !== null;
  const core = 72 + (clockSeconds ? 20 : 0) + (clock24 ? 0 : 24) + (clockDate ? 90 : 0);
  const both = music && timing;
  if (notch) {
    // the clock is behind the notch so it only grows for music and timers
    const wing = both ? 92 : music || timing ? 64 : 0;
    return { key: "rest", width: notch.width + 2 * wing, height: size, radius: 12, padding: 0, music, timing };
  }
  const width = both ? core + 2 * 92 : music || timing ? core + 2 * 64 : core + 78;
  return { key: "rest", width, height: size, radius: size / 2, padding: 0, music, timing };
}

function Rest({ width, height, clock, music, timing }: { width: number; height: number; clock: boolean; music: boolean; timing: boolean }) {
  const t = useTheme();
  const { clock24, clockSeconds, clockDate } = useSettings();
  const now = useStore(track);
  const { now: date } = useClock(1000);
  const bars = <Equalizer width={18} height={12} playing color={t.accent} />;
  const cover = <Cover src={now?.cover ?? ""} size={Math.min(20, height - 8)} radius={5} />;
  const ring = <TimerRing size={16} stroke={2} />;
  const both = music && timing;
  return (
    <Row width={width} height={height} paddingX={12} align="center">
      {both ? <Row gap={7} align="center">{ring}<TimerFigure size={11} /></Row> : music ? cover : timing ? ring : null}
      <Spacer flex={1} />
      <Row gap={8} align="center">
        {clock && <Say size={13} weight="semibold">{clockText(date, clock24, clockSeconds)}</Say>}
        {clock && clockDate && <Say size={11} muted>{date.toLocaleDateString("en-GB", { weekday: "short", day: "numeric", month: "short" })}</Say>}
      </Row>
      <Spacer flex={1} />
      {both ? <Row gap={8} align="center">{cover}{bars}</Row> : music ? bars : timing ? <TimerFigure size={11} /> : null}
    </Row>
  );
}

// what shows while the pointer is over the island
function ClockGlance() {
  const { clock24 } = useSettings();
  const t = useTheme();
  const { now } = useClock(1000);
  const days = Array.from({ length: 5 }, (_, index) => new Date(now.getFullYear(), now.getMonth(), now.getDate() - 1 + index));
  return (
    <Row width={382} height={112} align="center">
      <Column gap={8}>
        <Say size={12} weight="semibold" color={t.accent}>{now.toLocaleDateString("en-GB", { weekday: "long" })}</Say>
        <Row gap={10} align="end">
          {days.map((day, index) => <Say key={index} size={index === 1 ? 34 : 18} weight={index === 1 ? "heavy" : "semibold"} color={index === 1 ? t.ink : t.dim}>{day.getDate()}</Say>)}
        </Row>
        <Say size={11} muted>{now.toLocaleDateString("en-GB", { month: "long", year: "numeric" })}</Say>
      </Column>
      <Spacer flex={1} />
      <Say size={clock24 ? 58 : 36} weight="heavy">{clockText(now, clock24)}</Say>
    </Row>
  );
}

function MediaGlance() {
  const now = useStore(track);
  return (
    <Row width={582} height={112} gap={20} align="center">
      <Cover src={now?.cover ?? ""} size={112} radius={14} />
      <Column gap={4} flex={1}>
        <Say size={18} weight="bold">{now?.title ?? ""}</Say>
        <Say size={13} muted>{now?.artist ?? ""}</Say>
        <Say size={11} muted>{now?.album ?? ""}</Say>
      </Column>
      <Transport size={40} />
    </Row>
  );
}

function OsdView({ now }: { now: Osd }) {
  const t = useTheme();
  return (
    <Row width={260} height={44} paddingX={18} gap={12} align="center" justify="center">
      <Icon name={now.icon} size={14} color={t.ink} />
      <Box width={130} height={6} radius={3} background={t.raisedHover}>
        <Box width={Math.max(6, now.level * 130)} height={6} radius={3} background={t.accent} spring="snappy" />
      </Box>
      <Say size={11} weight="semibold" width={40} align="right">{now.label}</Say>
    </Row>
  );
}

function NoticeView({ now }: { now: Notice }) {
  const t = useTheme();
  return (
    <Row width={380} height={68} paddingX={18} gap={14} align="center">
      <Stack width={36} height={36} radius={18} background={t.accent}><Icon name={now.icon} size={16} color={t.accentText} /></Stack>
      <Column gap={2} flex={1}>
        <Say size={13} weight="semibold">{now.title}</Say>
        <Say size={11} muted>{now.text}</Say>
      </Column>
    </Row>
  );
}

// watches the volume once for every display
export function VolumeWatch() {
  const { volume, muted, deviceName } = useAudio();
  const before = useRef("");
  useEffect(() => {
    const now = `${Math.round(volume)} ${muted}`;
    // the first reading and a new device arent changes the user made
    const last = before.current;
    before.current = `${deviceName}|${now}`;
    if (!deviceName || !last.startsWith(`${deviceName}|`) || last === before.current) return;
    flash({ icon: speakerIcon(volume, muted), label: muted ? "Muted" : `${Math.round(volume)}%`, level: muted ? 0 : volume / 100 });
  }, [volume, muted, deviceName]);
  return null;
}

export function Island({ monitor, stage }: { monitor: HyprciderMonitor; stage: Stage }) {
  const t = useTheme();
  const settings = useSettings();
  const { workspaces } = useHyprcider();
  const open = useStore(panel);
  const level = useStore(osd);
  const latest = useStore(notices)[0];
  const { bar, notch } = stage;
  const size = capsule(bar);
  const rest = useRest(notch ? bar : settings.islandAttached ? bar : size, notch);
  const [near, setNear] = useState(false);
  const wait = useRef<ReturnType<typeof setTimeout> | undefined>(undefined);
  const [news, setNews] = useState<Notice | null>(null);

  useEffect(() => {
    if (!latest || Date.now() - latest.at.getTime() > 1000) return setNews(null);
    setNews(latest);
    const done = setTimeout(() => setNews(null), 5000);
    return () => clearTimeout(done);
  }, [latest?.id]);
  useEffect(() => () => clearTimeout(wait.current), []);
  const hover = (over: boolean) => {
    clearTimeout(wait.current);
    wait.current = setTimeout(() => setNear(over), over ? 80 : 260);
  };

  const whole = settings.barStyle === "island" && !notch;
  const attached = settings.islandAttached || notch !== null;
  const barTop = (bar - size) / 2;
  useReservedEdges({ top: stage.menu ? 0 : bar }, monitor.name); // macos keeps the menu bar clear itself

  const mine = open?.monitor === monitor.name ? open : null;
  let now: View;
  if (mine) {
    const count = workspacesFor(workspaces, monitor.name, settings.workspaceCount).length;
    const { width, height, view } = panelFor(mine.name, monitor, count);
    now = { key: mine.name, width, height, radius: 22, padding: PADDING, view };
  } else if (news && monitor.focused) {
    now = { key: "news", width: 380, height: 68, radius: 22, padding: 0, view: <NoticeView now={news} /> };
  } else if (level && monitor.focused) {
    now = { key: "osd", width: 260, height: 44, radius: 22, padding: 0, view: <OsdView now={level} /> };
  } else if (near && !whole) {
    now = { key: rest.music ? "song" : "clock", width: rest.music ? 620 : 420, height: 150, radius: 22, padding: 19, view: rest.music ? <MediaGlance /> : <ClockGlance /> };
  } else {
    now = { ...rest, view: <Rest width={rest.width} height={rest.height} clock={!notch} music={rest.music} timing={rest.timing} /> };
  }

  const width = Math.min(now.width, stage.width);
  const middle = notch?.middle ?? stage.width / 2;
  const top = attached ? 0 : barTop;
  const resting = now.key === "rest";
  // what opens starts below the notch
  const drop = notch && !resting ? bar : 0;
  const height = now.height + drop;
  const tall = Math.min(stage.height, 900);
  const side = rest.width / 2 + GAP;
  const zone = { position: "absolute" as const, y: barTop, height: size, spring: MORPH };

  return (
    <Surface
      id={`imposter-${monitor.name}`}
      screen="primary"
      x={stage.x}
      y={stage.y}
      width={stage.width}
      height={tall}
      radius={0}
      level="above-menu"
      showInFullscreen={false}
      clickThrough="auto"
      rememberPosition={false}
      onClickOutside={mine ? close : undefined}
    >
      <Box width={stage.width} height={tall}>
        {/* quickzsh puts whatever is new on top so each part keeps a box of its own and the panel stays above */}
        <Box key="bar" position="absolute" x={0} y={0} width={stage.width} height={tall}>
          {whole ? (
            <Row key="whole" position="absolute" x={0} y={barTop} width={stage.width} height={size} justify="center" opacity={resting ? 1 : 0} spring={MORPH}>
              <Row height={size} radius={size / 2} paddingX={6} background={t.island} align="center">
                <LeftZone monitor={monitor} size={size} bare />
                <Box width={rest.width} height={size} />
                <RightZone monitor={monitor} size={size} bare />
              </Row>
            </Row>
          ) : (
            [
              <Row key="left" {...zone} right={stage.width - middle + side}>
                <LeftZone monitor={monitor} size={size} />
              </Row>,
              <Row key="right" {...zone} left={middle + side}>
                <RightZone monitor={monitor} size={size} />
              </Row>,
            ]
          )}
        </Box>
        <Box key="fill" position="absolute" x={0} y={0} width={stage.width} height={tall}>
          <Box
            position="absolute"
            x={middle - width / 2}
            y={top}
            width={width}
            height={height}
            radius={attached && resting ? 12 : now.radius}
            earRadius={attached ? (notch && resting ? 0 : 10) : undefined}
            background={whole && resting ? "#00000000" : t.island}
            spring={MORPH}
          />
        </Box>
        <Box
          key="island"
          id={`imposter-island-${monitor.name}`}
          position="absolute"
          x={middle - width / 2}
          y={top}
          width={width}
          height={height}
          radius={now.radius}
          clip
          spring={MORPH}
          onHoverStart={() => hover(true)}
          onHoverEnd={() => hover(false)}
          onClick={resting || near || level ? () => !mine && toggle("centre", monitor.name) : undefined}
        >
          <Box key={now.key} position="absolute" x={now.padding} y={now.padding + drop} width={width - 2 * now.padding} height={now.height - 2 * now.padding} enter="fade" exit="fade">
            {now.view}
          </Box>
        </Box>
      </Box>
    </Surface>
  );
}
