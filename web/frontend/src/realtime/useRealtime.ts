/**
 * Tempo real: WebSocket /ws do backend -> cache do TanStack Query.
 *
 * O backend faz broadcast de duas mensagens (app/mqtt.py):
 *   {kind:"device", device_id, availability, state, rssi, firmware, last_seen_at}
 *   {kind:"event",  device_id, event:{id,tipo,origem,detalhe,ts}}
 * Aqui elas sao aplicadas DIRETO no cache (lista, detalhe e historico), sem
 * refetch - e assim que o sensor da tranca confirma, o card muda de cor.
 *
 * Reconexao com backoff exponencial (1 s -> 30 s); ao reconectar, a lista e
 * recarregada para cobrir o que se perdeu no intervalo. O servidor ignora o que
 * o cliente manda, entao um "ping" periodico serve so de keepalive.
 */

import { useEffect, useState } from "react";
import { useQueryClient, type QueryClient } from "@tanstack/react-query";

import { wsUrl } from "../api/client";
import { keys } from "../api/hooks";
import type { Device, LockEvent, WsMessage } from "../api/types";

const PING_MS = 25_000;
const MAX_BACKOFF_MS = 30_000;
const EVENTS_CACHE_MAX = 200;

function apply(qc: QueryClient, msg: WsMessage): void {
  const list = qc.getQueryData<Device[]>(keys.devices);
  const known = list?.find((d) => d.device_id === msg.device_id);

  if (msg.kind === "device") {
    if (!known) {
      // tranca que o cache ainda nao viu (cadastrada em outra aba): recarrega
      qc.invalidateQueries({ queryKey: keys.devices });
      return;
    }
    const patch: Partial<Device> = {
      availability: msg.availability,
      state: msg.state,
      rssi: msg.rssi,
      firmware: msg.firmware,
      last_seen_at: msg.last_seen_at,
    };
    qc.setQueryData<Device[]>(keys.devices, (old) =>
      old?.map((d) => (d.device_id === msg.device_id ? { ...d, ...patch } : d)),
    );
    qc.setQueryData<Device>(keys.device(known.id), (old) => (old ? { ...old, ...patch } : old));
    return;
  }

  if (msg.kind === "event" && known) {
    const ev: LockEvent = { ...msg.event, ator: null };
    qc.setQueryData<LockEvent[]>(keys.events(known.id), (old) =>
      old ? [ev, ...old.filter((e) => e.id !== ev.id)].slice(0, EVENTS_CACHE_MAX) : old,
    );
  }
}

export type RealtimeStatus = "connected" | "connecting" | "off";

export function useRealtime(token: string | null): RealtimeStatus {
  const qc = useQueryClient();
  const [status, setStatus] = useState<RealtimeStatus>("off");

  useEffect(() => {
    if (!token) {
      setStatus("off");
      return;
    }
    let ws: WebSocket | null = null;
    let closed = false;
    let attempt = 0;
    let reconnectTimer: number | undefined;
    let pingTimer: number | undefined;

    const connect = () => {
      setStatus("connecting");
      ws = new WebSocket(wsUrl(token));
      ws.onopen = () => {
        attempt = 0;
        setStatus("connected");
        qc.invalidateQueries({ queryKey: keys.devices });
        pingTimer = window.setInterval(() => {
          if (ws?.readyState === WebSocket.OPEN) ws.send("ping");
        }, PING_MS);
      };
      ws.onmessage = (e: MessageEvent<string>) => {
        let msg: WsMessage;
        try {
          msg = JSON.parse(e.data) as WsMessage;
        } catch {
          return;
        }
        apply(qc, msg);
      };
      ws.onerror = () => ws?.close();
      ws.onclose = () => {
        window.clearInterval(pingTimer);
        if (closed) return;
        setStatus("connecting");
        const delay = Math.min(MAX_BACKOFF_MS, 1000 * 2 ** attempt++);
        reconnectTimer = window.setTimeout(connect, delay);
      };
    };
    connect();

    return () => {
      closed = true;
      window.clearTimeout(reconnectTimer);
      window.clearInterval(pingTimer);
      if (!ws) return;
      // fechar um socket ainda em CONNECTING gera aviso no console (acontece no
      // double-mount do StrictMode em dev): deixa abrir e fecha em seguida
      if (ws.readyState === WebSocket.CONNECTING) {
        const s = ws;
        s.onopen = () => s.close();
        s.onmessage = null;
      } else {
        ws.close();
      }
    };
  }, [token, qc]);

  return status;
}
