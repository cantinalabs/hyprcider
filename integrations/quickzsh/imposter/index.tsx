/** @jsxImportSource quickzsh */
// a port of impasto for quickzsh and hyprcider
// https://github.com/andreumassanet/impasto
// Copyright (C) andreumassanet and the authors of this port, GPL-3.0
import { useControl, useEffect, useHotkeys, useMemo, useScreen, useState } from "quickzsh";
import { useHyprcider, type HyprciderMonitor } from "../hyprcider/index";
import { History } from "./cards";
import { Desktop } from "./desktop";
import { Island, VolumeWatch } from "./island";
import { parseTimer, stageOf, stages } from "./logic";
import { change, useSettings, watchSettings } from "./settings";
import { close, PANELS, toggle, type PanelName } from "./state";
import { addTask, Sources, startTimer, stopTimer } from "./system";
import { PALETTES } from "./theme";

// without hyprcider the displays come from quickzsh and there are no workspaces
function useDisplays(): HyprciderMonitor[] {
  const { connected, monitors } = useHyprcider();
  const { displays } = useScreen();
  const [waited, setWaited] = useState(false);
  useEffect(() => {
    const timeout = setTimeout(() => setWaited(true), 800);
    return () => clearTimeout(timeout);
  }, []);
  return useMemo(() => {
    if (connected || !waited) return monitors;
    const places = stages(displays);
    return displays.map((display, index) => ({
      id: display.id,
      name: String(display.id),
      focused: display.isMain,
      workspace: 0,
      special: null,
      workArea: { x: display.x, y: places[index]!.y + display.menuBarHeight, width: display.width, height: display.height - display.menuBarHeight },
    }));
  }, [connected, waited, monitors, displays]);
}

export function command(args: string[], monitor: string): string {
  const [name = "", ...rest] = args;
  if (PANELS.includes(name as PanelName) && !rest.length) return toggle(name as PanelName, monitor), "ok";
  const text = rest.join(" ");
  switch (name) {
    case "close":
      return close(), "ok";
    case "timer": {
      if (text === "stop") return stopTimer(), "ok";
      const found = parseTimer(text);
      return found ? (startTimer(found.ms, found.label), "ok") : "That isn't a time. Try 5:30, 1h30 or 25 tea.";
    }
    case "task":
      return text.trim() ? (addTask(text.trim()), "ok") : "Say what the task is.";
    case "palette":
      if (!PALETTES.some((entry) => entry.id === text)) return `Palettes: ${PALETTES.map((entry) => entry.id).join(", ")}`;
      return change({ palette: text }), "ok";
    default:
      return `Use ${PANELS.join(", ")}, close, timer TIME [NAME], timer stop, task TEXT or palette NAME.`;
  }
}

export function Imposter() {
  const displays = useDisplays();
  const places = stages(useScreen().displays);
  const { keys, widgets } = useSettings();
  const focused = (displays.find((display) => display.focused) ?? displays[0])?.name ?? "";
  useEffect(watchSettings, []);
  useControl("imposter", (args) => command(args, focused));
  useHotkeys(Object.fromEntries(Object.entries(keys).filter(([name]) => PANELS.includes(name as PanelName)).map(([name, key]) => [key.toLowerCase(), () => toggle(name as PanelName, focused)])));
  return (
    <>
      <Sources />
      <History />
      <VolumeWatch />
      {displays.map((display) => {
        const stage = stageOf(places, display.workArea);
        return stage && <Island key={display.name} monitor={display} stage={stage} />;
      })}
      {widgets.length > 0 && displays[0] && <Desktop key={displays[0].name} monitor={displays[0]} />}
    </>
  );
}
