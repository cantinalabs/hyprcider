/** @jsxImportSource quickzsh */
// the detail cards the island opens and the same facts for the control centre and the desktop
import { Column, Equalizer, Icon, Image, Row, Slider, Spacer, Stack, useAudio, useBattery, useClock, useDisk, useEffect, useInterval, useNetwork, useState, useSystemStats, type Child, type VNode } from "quickzsh";
import { useHyprcider } from "../hyprcider/index";
import { clockText, countdown, monthGrid } from "./logic";
import { useSettings } from "./settings";
import { show, type CardName } from "./state";
import { store, useStore } from "./store";
import { bluetooth, brightness, holdTimer, microphone, notices, open, openPane, played, player, refreshBluetooth, refreshMicrophone, remaining, restartTimer, run, seek, setVolume, startTimer, stopTimer, timer, timerText, toggleBluetooth, toggleMicrophone, toggleMute, toggleWifi, track, weather, wifi } from "./system";
import { TIMER, useTheme } from "./theme";
import { Fact, Gauge, Level, List, Pill, Round, Rule, Say, Spark } from "./ui";

export const speakerIcon = (volume: number, muted: boolean) =>
  muted || volume <= 0 ? "speaker.slash.fill" : volume < 34 ? "speaker.wave.1.fill" : volume < 67 ? "speaker.wave.2.fill" : "speaker.wave.3.fill";
export const batteryIcon = (percent: number, charging: boolean) => (charging ? "battery.100percent.bolt" : `battery.${Math.round(percent / 25) * 25}percent`);
export const networkIcon = (connected: boolean, type: string) => (!connected ? "wifi.slash" : type === "ethernet" ? "cable.connector" : type === "cellular" ? "antenna.radiowaves.left.and.right" : "wifi");
export const mmss = (seconds: number) => `${Math.floor(seconds / 60)}:${String(Math.floor(seconds % 60)).padStart(2, "0")}`;

// the last two minutes for the graphs
const history = store<{ cpu: number[]; memory: number[] }>({ cpu: [], memory: [] });
export function History() {
  const { cpu, memoryPercent } = useSystemStats();
  useEffect(() => history.set((now) => ({ cpu: [...now.cpu, cpu].slice(-60), memory: [...now.memory, memoryPercent].slice(-60) })), [cpu, memoryPercent]);
  return null;
}
export const useHistory = () => useStore(history);

// every card opens with a mark and two lines
function Head({ mark, title, note, children }: { mark: Child; title: string; note: string; children?: Child }) {
  return (
    <Row height={44} gap={14} align="center">
      <Stack width={44} height={44}>{mark}</Stack>
      <Column gap={2} flex={1}>
        <Say size={16} weight="semibold">{title}</Say>
        <Say size={11} muted>{note}</Say>
      </Column>
      {children}
    </Row>
  );
}

const Glyph = ({ name, size = 24, color }: { name: string; size?: number; color?: string }) => {
  const t = useTheme();
  return <Icon name={name} size={size} color={color ?? t.ink} />;
};

export function Cover({ src, size, radius = 10 }: { src: string; size: number; radius?: number }) {
  const t = useTheme();
  return (
    <Stack width={size} height={size} radius={radius} background={t.raisedHover} clip>
      <Icon name="music.note" size={size * 0.36} color={t.muted} />
      {src && <Image src={src} width={size} height={size} />}
    </Stack>
  );
}

export function Transport({ size = 34 }: { size?: number }) {
  const now = useStore(track);
  return (
    <Row gap={6} align="center" justify="center">
      <Round icon="backward.fill" size={size} glyph={size * 0.36} onClick={() => player("previous track")} />
      <Round icon={now?.playing ? "pause.fill" : "play.fill"} size={size + 6} glyph={size * 0.46} onClick={() => player("playpause")} />
      <Round icon="forward.fill" size={size} glyph={size * 0.36} onClick={() => player("next track")} />
    </Row>
  );
}

export function Progress({ width }: { width: number }) {
  const t = useTheme();
  const now = useStore(track);
  useClock(1000);
  const at = now ? played(now) : 0;
  return (
    <Column gap={2} width={width} align="stretch">
      <Slider width={width} height={14} baseHeight={4} hoverHeight={6} knobSize={10} value={now?.duration ? at / now.duration : 0} fillColor={t.accent} trackColor={t.dim} onCommit={seek} />
      <Row>
        <Say size={10} muted>{mmss(at)}</Say>
        <Spacer flex={1} />
        <Say size={10} muted>{mmss(now?.duration ?? 0)}</Say>
      </Row>
    </Column>
  );
}

function MediaCard() {
  const t = useTheme();
  const now = useStore(track);
  if (!now) return <Head mark={<Glyph name="music.note" />} title="Nothing playing" note="Music and Spotify show here" />;
  return (
    <Column gap={12} align="stretch">
      <Row gap={14} align="center">
        <Cover src={now.cover} size={72} />
        <Column gap={3} flex={1}>
          <Say size={16} weight="semibold">{now.title}</Say>
          <Say size={12} muted>{now.artist}</Say>
          <Say size={11} muted>{now.album}</Say>
        </Column>
        <Equalizer width={20} height={16} playing={now.playing} color={t.accent} />
      </Row>
      <Progress width={340} />
      <Transport />
    </Column>
  );
}

function BatteryCard() {
  const t = useTheme();
  const { percent, charging, pluggedIn, lowPowerMode, hasBattery } = useBattery();
  const [facts, setFacts] = useState({ cycles: "—", health: "—", left: "—", watts: "—" });
  useEffect(() => {
    void Promise.all([run(["pmset", "-g", "batt"]), run(["ioreg", "-rn", "AppleSmartBattery"])]).then(([power, report]) => {
      const of = (name: string) => Number(new RegExp(`"${name}" = (\\d+)`).exec(report)?.[1]);
      const current = Number(BigInt.asIntN(64, BigInt(/"Amperage" = (\d+)/.exec(report)?.[1] ?? 0)));
      const watts = Math.abs((of("Voltage") * current) / 1e6);
      const health = (of("AppleRawMaxCapacity") / of("DesignCapacity")) * 100;
      setFacts({
        cycles: String(of("CycleCount") || "—"),
        health: health ? `${Math.round(health)}%` : "—",
        left: /(\d+:\d\d) remaining/.exec(power)?.[1]?.replace(/^0:00$/, "—") ?? "—",
        watts: watts ? `${watts.toFixed(1)} W` : "—",
      });
    });
  }, [percent, charging]);
  if (!hasBattery) return <Head mark={<Glyph name="powerplug.fill" />} title="No battery" note="On mains power" />;
  const color = percent <= 20 && !charging ? t.red : t.green;
  return (
    <Column gap={14} align="stretch">
      <Head mark={<Gauge value={percent / 100} color={color}><Say size={12} weight="semibold">{percent}</Say></Gauge>} title={`${percent}%`} note={charging ? "Charging" : pluggedIn ? "Plugged in" : lowPowerMode ? "On battery · Low Power" : "On battery"}>
        <Round icon="gearshape.fill" size={32} glyph={12} onClick={() => openPane("com.apple.Battery-Settings.extension")} />
      </Head>
      <Column gap={8} align="stretch">
        <Fact label={charging ? "Until full" : "Remaining"} value={facts.left} />
        <Fact label="Power" value={facts.watts} />
        <Fact label="Health" value={facts.health} />
        <Fact label="Cycles" value={facts.cycles} />
      </Column>
    </Column>
  );
}

function VolumeCard() {
  const { volume, muted, deviceName } = useAudio();
  const input = useStore(microphone);
  useEffect(() => void refreshMicrophone(), []);
  return (
    <Column gap={14} align="stretch">
      <Head mark={<Gauge value={muted ? 0 : volume / 100} icon={speakerIcon(volume, muted)} />} title={muted ? "Muted" : `${Math.round(volume)}%`} note={deviceName || "Output"}>
        <Round icon="gearshape.fill" size={32} glyph={12} onClick={() => openPane("com.apple.Sound-Settings.extension")} />
      </Head>
      <Level icon={speakerIcon(volume, muted)} value={volume / 100} label={`${Math.round(volume)}%`} width={340} onChange={(next) => setVolume(next * 100)} onIcon={toggleMute} />
      <Row gap={8}>
        <Pill label={muted ? "Unmute" : "Mute"} icon="speaker.slash.fill" active={muted} onClick={toggleMute} />
        <Pill label={input > 0 ? "Mic live" : "Mic muted"} icon={input > 0 ? "mic.fill" : "mic.slash.fill"} active={input <= 0} onClick={toggleMicrophone} />
      </Row>
    </Column>
  );
}

const Graph = ({ label, value, values, color }: { label: string; value: string; values: number[]; color: string }) => (
  <Column gap={4} width={164} align="stretch">
    <Row>
      <Say size={11} muted>{label}</Say>
      <Spacer flex={1} />
      <Say size={11} weight="semibold">{value}</Say>
    </Row>
    <Spark values={values} width={164} height={40} color={color} />
  </Column>
);

function StatsCard() {
  const t = useTheme();
  const { cpu, memoryPercent, memoryUsedGB, memoryTotalGB } = useSystemStats();
  const { usedPercent, freeGB } = useDisk();
  const past = useHistory();
  const [top, setTop] = useState<{ name: string; cpu: string }[]>([]);
  const read = () =>
    void run(["ps", "-Aceo", "pcpu=,comm=", "-r"]).then((text) =>
      setTop(text.split("\n").slice(0, 4).map((line) => ({ cpu: `${/^\s*([\d.,]+)/.exec(line)?.[1] ?? 0}%`, name: line.replace(/^\s*[\d.,]+\s+/, "") }))),
    );
  useEffect(read, []);
  useInterval(read, 4000);
  return (
    <Column gap={14} align="stretch">
      <Head mark={<Gauge value={cpu / 100} color={t.accent} icon="cpu" />} title={`${Math.round(cpu)}%`} note={`${memoryUsedGB.toFixed(1)} of ${Math.round(memoryTotalGB)} GB memory`}>
        <Round icon="arrow.up.forward.app" size={32} glyph={12} onClick={() => open("-a", "Activity Monitor")} />
      </Head>
      <Row gap={12}>
        <Graph label="Processor" value={`${Math.round(cpu)}%`} values={past.cpu} color={t.accent} />
        <Graph label="Memory" value={`${Math.round(memoryPercent)}%`} values={past.memory} color={t.green} />
      </Row>
      <Fact label="Disk" value={`${Math.round(usedPercent)}% used · ${Math.round(freeGB)} GB free`} />
      <Rule />
      <Column gap={2} align="stretch">
        {[0, 1, 2, 3].map((index) => <Fact key={index} label={top[index]?.name ?? ""} value={top[index]?.cpu ?? ""} />)}
      </Column>
    </Column>
  );
}

function NetworkCard() {
  const t = useTheme();
  const { connected, interfaceType, interfaceName, ip } = useNetwork();
  const air = useStore(wifi);
  const name = interfaceType === "wifi" ? air.name || "Wi-Fi" : interfaceType === "ethernet" ? "Ethernet" : "Network";
  return (
    <Column gap={14} align="stretch">
      <Head mark={<Glyph name={networkIcon(connected, interfaceType)} color={connected ? t.accent : t.muted} />} title={connected ? name : "Offline"} note={connected ? "Connected" : air.on ? "No connection" : "Wi-Fi is off"}>
        <Round icon="gearshape.fill" size={32} glyph={12} onClick={() => openPane("com.apple.wifi-settings-extension")} />
      </Head>
      <Column gap={8} align="stretch">
        <Fact label="Address" value={ip || "—"} />
        <Fact label="Interface" value={interfaceName || "—"} />
      </Column>
      <Row><Pill label={air.on ? "Turn Wi-Fi off" : "Turn Wi-Fi on"} icon="wifi" onClick={() => void toggleWifi()} /></Row>
    </Column>
  );
}

function BluetoothCard() {
  const t = useTheme();
  const { on, devices } = useStore(bluetooth);
  useEffect(() => void refreshBluetooth(), []);
  return (
    <Column gap={14} align="stretch">
      <Head mark={<Glyph name={on ? "dot.radiowaves.left.and.right" : "antenna.radiowaves.left.and.right.slash"} color={on ? t.accent : t.muted} />} title="Bluetooth" note={!on ? "Off" : devices.length ? `${devices.length} connected` : "No devices"}>
        <Round icon="gearshape.fill" size={32} glyph={12} onClick={() => openPane("com.apple.BluetoothSettings")} />
      </Head>
      <List items={devices} rowHeight={22} gap={8} height={82} empty="Nothing connected" row={(device) => <Fact key={device.name} label={device.name} value={device.battery || "Connected"} />} />
      <Row><Pill label={on ? "Turn off" : "Turn on"} icon="power" onClick={() => void toggleBluetooth()} /></Row>
    </Column>
  );
}

const twoDigits = (n: number) => String(n).padStart(2, "0");

export function Hours({ count, size = 11, gap = 0 }: { count: number; size?: number; gap?: number }) {
  const now = useStore(weather);
  return (
    <Row gap={gap} justify="between" align="center">
      {(now?.hours ?? []).slice(0, count).map((hour) => (
        <Column key={hour.hour} gap={6} align="center" width={36}>
          <Say size={size - 1} muted>{`${twoDigits(hour.hour)}h`}</Say>
          <Icon name={hour.symbol} size={size + 3} color="#ffffff" />
          <Say size={size} weight="medium">{`${hour.temperature}°`}</Say>
        </Column>
      ))}
    </Row>
  );
}

function WeatherCard() {
  const now = useStore(weather);
  if (!now) return <Head mark={<Glyph name="cloud.fill" />} title="No forecast" note="wttr.in hasn't answered yet" />;
  return (
    <Column gap={14} align="stretch">
      <Head mark={<Glyph name={now.symbol} size={30} />} title={`${now.temperature}° ${now.place}`} note={`${now.description} · feels ${now.feels}°`} />
      <Hours count={6} />
      <Row>
        <Say size={11} muted>{`${now.low}° to ${now.high}°`}</Say>
        <Spacer flex={1} />
        <Say size={11} muted>{`${now.humidity}% · ${now.wind}`}</Say>
      </Row>
    </Column>
  );
}

export function Month({ width, row = 30, controls }: { width: number; row?: number; controls?: boolean }) {
  const t = useTheme();
  const { now } = useClock(60_000);
  const [offset, move] = useState(0);
  const month = new Date(now.getFullYear(), now.getMonth() + (controls ? offset : 0), 1);
  const cell = width / 7;
  const size = Math.min(row, cell) - 4;
  return (
    <Column width={width} align="stretch">
      <Row height={30} align="center">
        <Say size={13} weight="semibold">{month.toLocaleDateString("en-GB", { month: "long", year: "numeric" })}</Say>
        <Spacer flex={1} />
        {controls && offset !== 0 && <Round icon="circle.fill" size={26} glyph={6} color={t.accent} onClick={() => move(0)} />}
        {controls && <Round icon="chevron.left" size={26} glyph={10} onClick={() => move(offset - 1)} />}
        {controls && <Round icon="chevron.right" size={26} glyph={10} onClick={() => move(offset + 1)} />}
      </Row>
      <Row height={22} align="center">
        {["M", "T", "W", "T", "F", "S", "S"].map((day, index) => <Say key={index} size={10} muted width={cell} align="center">{day}</Say>)}
      </Row>
      {monthGrid(month.getFullYear(), month.getMonth()).map((week, index) => (
        <Row key={index} height={row}>
          {week.map(({ date, inside }) => {
            const today = date.toDateString() === now.toDateString();
            return (
              <Stack key={date.getTime()} width={cell} height={row}>
                <Stack width={size} height={size} radius={size / 2} background={today ? t.accent : "#00000000"}>
                  <Say size={11} weight={today ? "semibold" : "regular"} color={today ? t.accentText : inside ? t.ink : t.dim}>{date.getDate()}</Say>
                </Stack>
              </Stack>
            );
          })}
        </Row>
      ))}
    </Column>
  );
}

function CalendarCard() {
  return (
    <Column gap={10} align="stretch">
      <Month width={340} row={34} controls />
      <Row><Pill label="Open Calendar" icon="calendar" onClick={() => open("-a", "Calendar")} /></Row>
    </Column>
  );
}

export function TimerRing({ size, stroke = 3, children }: { size: number; stroke?: number; children?: Child }) {
  const now = useStore(timer);
  useClock(1000);
  return <Gauge value={now ? remaining(now) / now.duration : 0} size={size} stroke={stroke} color={TIMER}>{children}</Gauge>;
}
export function TimerFigure({ size = 13, weight = "semibold" as const }: { size?: number; weight?: "semibold" | "bold" }) {
  const now = useStore(timer);
  useClock(1000);
  return <Say size={size} weight={weight} mono={size < 14}>{now ? timerText(now) : countdown(0)}</Say>;
}

function TimerCard() {
  const now = useStore(timer);
  return (
    <Column gap={14} align="stretch">
      <Row gap={14} align="center" height={44}>
        <TimerRing size={44} />
        <Column gap={2} flex={1}>
          <TimerFigure size={20} />
          <Say size={11} muted>{now ? now.label || (now.end ? "Counting down" : "Held") : "No timer"}</Say>
        </Column>
      </Row>
      {now ? (
        <Row gap={8}>
          <Pill label={now.end ? "Hold" : "Resume"} icon={now.end ? "pause.fill" : "play.fill"} active onClick={holdTimer} />
          <Pill label="Restart" icon="arrow.counterclockwise" onClick={restartTimer} />
          <Pill label="Stop" icon="xmark" onClick={stopTimer} />
        </Row>
      ) : (
        <Row gap={8}>{[5, 15, 25, 60].map((minutes) => <Pill key={minutes} label={`${minutes} min`} onClick={() => startTimer(minutes * 60_000)} />)}</Row>
      )}
    </Column>
  );
}

// macos keeps other apps notifications to itself so this shows who asks for attention
export function Attention({ height }: { height: number }) {
  const t = useTheme();
  const { windows, dispatch } = useHyprcider();
  const { clock24 } = useSettings();
  const own = useStore(notices);
  const rows = [
    ...windows.filter((window) => window.urgent).map((window) => ({ key: `w${window.id}`, icon: "bell.badge.fill", title: window.app, text: window.title || "Wants attention", act: () => void dispatch("focuswindow", `address:0x${window.id.toString(16)}`) })),
    ...own.map((notice) => ({ key: `n${notice.id}`, icon: notice.icon, title: notice.title, text: `${notice.text} · ${clockText(notice.at, clock24)}`, act: () => notices.set((all) => all.filter((other) => other.id !== notice.id)) })),
  ];
  return (
    <List
      items={rows}
      rowHeight={46}
      height={height}
      gap={4}
      empty="Nothing new"
      row={(entry) => (
        <Row key={entry.key} height={46} gap={12} paddingX={10} align="center" radius={8} hover={{ background: t.raisedHover }} background="#ffffff00" onClick={entry.act}>
          <Icon name={entry.icon} size={14} color={t.accent} />
          <Column gap={2} flex={1}>
            <Say size={12} weight="semibold">{entry.title}</Say>
            <Say size={11} muted>{entry.text}</Say>
          </Column>
        </Row>
      )}
    />
  );
}
export function useAttention(): number {
  return useHyprcider().windows.filter((window) => window.urgent).length + useStore(notices).length;
}

const AttentionCard = () => (
  <Column gap={10} align="stretch">
    <Say size={16} weight="semibold">Notifications</Say>
    <Attention height={196} />
  </Column>
);

export const CARD: Record<CardName, { height: number; view: () => VNode | null }> = {
  attention: { height: 266, view: AttentionCard },
  network: { height: 194, view: NetworkCard },
  bluetooth: { height: 224, view: BluetoothCard },
  volume: { height: 184, view: VolumeCard },
  battery: { height: 212, view: BatteryCard },
  stats: { height: 316, view: StatsCard },
  weather: { height: 186, view: WeatherCard },
  calendar: { height: 336, view: CalendarCard },
  media: { height: 214, view: MediaCard },
  timer: { height: 128, view: TimerCard },
};
export const CARD_WIDTH = 380;

export const openCard = (name: CardName, monitor: string) => () => show(name, monitor);
export const useBrightness = () => useStore(brightness);
