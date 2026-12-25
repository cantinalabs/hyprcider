import { useEffect, useRef, useState } from "quickzsh";
import { hyprcider, type Edges, type HyprciderEvent, type HyprciderState } from "./connector";

const actions = {
  dispatch: (name: string, arg = "") => hyprcider.dispatch(`${name} ${arg}`.trim()), // any dispatcher from the config
  request: (command: string) => hyprcider.request(command), // what hyprctl answers and j/ gives json
};

export type Hyprcider = HyprciderState & typeof actions;

// all that hyprcider knows and it stays up to date
export function useHyprcider(): Hyprcider {
  const [state, setState] = useState<HyprciderState>(() => hyprcider.getFullState());
  useEffect(() => hyprcider.watch(setState), []);
  return { ...state, ...actions };
}

// calls back for every event on hyprciders event socket
export function useHyprciderEvent(listener: HyprciderEvent) {
  const latest = useRef(listener);
  latest.current = listener;
  useEffect(() => hyprcider.onEvent((name, data) => latest.current(name, data)), []);
}

// keeps windows clear of a bar on one display or on all without a name
export function useReservedEdges(edges: Edges, monitor = "") {
  const owner = useRef({}).current;
  const { top = 0, bottom = 0, left = 0, right = 0 } = edges;
  useEffect(() => {
    hyprcider.reserve(owner, monitor, { top, bottom, left, right });
    return () => hyprcider.reserve(owner, monitor, null);
  }, [top, bottom, left, right, monitor]);
}
