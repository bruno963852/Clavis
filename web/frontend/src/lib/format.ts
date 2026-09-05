/**
 * Formatacao e rotulos em portugues: datas, estado da tranca, eventos.
 *
 * Os tipos/origens dos eventos espelham o firmware (monitor_controller.c) e o
 * backend (commands.py / mqtt_agent.c); o que nao for conhecido cai num rotulo
 * generico com o texto bruto, para nunca esconder um evento novo.
 */

import type { Device, LockEvent } from "../api/types";

/** Datas do backend: em dev (SQLite) podem vir sem fuso -> tratar como UTC. */
export function parseTs(s: string | null | undefined): Date | null {
  if (!s) return null;
  const hasTz = /(Z|[+-]\d{2}:?\d{2})$/.test(s);
  const d = new Date(hasTz ? s : s + "Z");
  return Number.isNaN(d.getTime()) ? null : d;
}

const timeFmt = new Intl.DateTimeFormat("pt-BR", { hour: "2-digit", minute: "2-digit" });
const dayFmt = new Intl.DateTimeFormat("pt-BR", { day: "2-digit", month: "2-digit" });
const fullFmt = new Intl.DateTimeFormat("pt-BR", {
  day: "2-digit",
  month: "2-digit",
  year: "numeric",
  hour: "2-digit",
  minute: "2-digit",
  second: "2-digit",
});

export function fmtTime(d: Date): string {
  return timeFmt.format(d);
}

export function fmtFull(d: Date): string {
  return fullFmt.format(d);
}

/** "hoje 14:32" · "ontem 09:12" · "03/09 18:40" */
export function fmtWhen(d: Date, now: Date = new Date()): string {
  const startToday = new Date(now.getFullYear(), now.getMonth(), now.getDate()).getTime();
  const t = d.getTime();
  if (t >= startToday) return `hoje ${fmtTime(d)}`;
  if (t >= startToday - 86_400_000) return `ontem ${fmtTime(d)}`;
  return `${dayFmt.format(d)} ${fmtTime(d)}`;
}

/** "agora" · "há 3 min" · "há 2 h" · "há 5 d" */
export function fmtRelative(d: Date, now: number = Date.now()): string {
  const s = Math.max(0, Math.round((now - d.getTime()) / 1000));
  if (s < 45) return "agora";
  const m = Math.round(s / 60);
  if (m < 60) return `há ${m} min`;
  const h = Math.round(m / 60);
  if (h < 48) return `há ${h} h`;
  return `há ${Math.round(h / 24)} d`;
}

// --- Estado da tranca --------------------------------------------------

export type DeviceStatus = "locked" | "unlocked" | "offline" | "unknown";

export function deviceStatus(d: Device): DeviceStatus {
  if (d.availability !== "online") return "offline";
  if (d.state === "LOCKED") return "locked";
  if (d.state === "UNLOCKED") return "unlocked";
  return "unknown";
}

export const STATUS_LABEL: Record<DeviceStatus, string> = {
  locked: "Trancada",
  unlocked: "Destrancada",
  offline: "Offline",
  unknown: "Sem estado",
};

/** "−52 dBm" (sinal menos tipografico, como no design). */
export function fmtRssi(rssi: number | null | undefined): string {
  if (rssi === null || rssi === undefined) return "—";
  return `${rssi < 0 ? "−" : ""}${Math.abs(rssi)} dBm`;
}

/** Qualidade grosseira do sinal Wi-Fi para o icone. */
export function rssiQuality(rssi: number | null | undefined): "good" | "fair" | "poor" | "none" {
  if (rssi === null || rssi === undefined) return "none";
  if (rssi >= -65) return "good";
  if (rssi >= -75) return "fair";
  return "poor";
}

// --- Eventos -----------------------------------------------------------

export type Tone = "ok" | "warn" | "danger" | "neutral" | "accent";

export interface EventView {
  label: string;
  tone: Tone;
  /** detalhe curto para a segunda linha (quando nao entrou no rotulo) */
  extra?: string;
}

/** tranca_status_t (firmware/components/tranca/include/tranca.h). */
const OPERACAO_STATUS: Record<string, EventView> = {
  "0": { label: "Operação do ESP concluída", tone: "ok", extra: "confirmada pelo sensor" },
  "1": { label: "Operação do ESP falhou", tone: "danger", extra: "sensor não confirmou (senha errada, emperrada…)" },
  "2": { label: "Operação do ESP recusada", tone: "warn", extra: "teclado físico em uso" },
  "3": { label: "Operação do ESP abortada", tone: "warn", extra: "colisão com o usuário no teclado" },
};

const RESULT_PT: Record<string, string> = {
  CONFIRMADO: "confirmado pelo sensor",
  FALHOU: "falhou",
};

export function eventView(ev: Pick<LockEvent, "tipo" | "detalhe">): EventView {
  const det = ev.detalhe ?? "";
  switch (ev.tipo) {
    case "TRANCADA":
      return { label: "Trancada", tone: "ok" };
    case "DESTRANCADA":
      return { label: "Destrancada", tone: "warn" };
    case "ONLINE":
      return { label: "Conectou ao servidor", tone: "accent" };
    case "BOTAO":
      return { label: "Botão físico acionado", tone: "neutral" };
    case "USUARIO_INICIO":
      return { label: "Atividade no teclado físico", tone: "neutral" };
    case "USUARIO_FIM":
      return { label: "Fim da atividade no teclado", tone: "neutral" };
    case "TAMPA_ABERTA":
      return { label: "Tampa do teclado aberta", tone: "danger" };
    case "TAMPA_FECHADA":
      return { label: "Tampa do teclado fechada", tone: "neutral" };
    case "TECLA":
      return { label: "Tecla digitada", tone: "neutral", extra: det || undefined };
    case "SENHA_VISITANTE_USADA":
      return { label: "Senha de visitante usada", tone: "warn" };
    case "OPERACAO":
      // detalhe = tranca_status_t do firmware (tranca.h)
      return OPERACAO_STATUS[det] ?? { label: "Operação do ESP", tone: "neutral", extra: det ? `status ${det}` : undefined };
    case "COMANDO_RECUSADO":
      return { label: "Comando recusado", tone: "danger", extra: det || undefined };
    case "COMANDO_ABRIR":
      return { label: "Comando: abrir", tone: "accent" };
    case "COMANDO_TRANCAR":
      return { label: "Comando: trancar", tone: "accent" };
    case "COMANDO_CFG":
      return { label: "Comando de configuração", tone: "accent", extra: det || undefined };
    case "COMANDO_MQTT": {
      // detalhe: "LOCK CONFIRMADO" | "UNLOCK FALHOU"
      const [cmd, res] = det.split(" ");
      const acao = cmd === "LOCK" ? "Trancar" : cmd === "UNLOCK" ? "Abrir" : cmd || "Comando";
      const r = RESULT_PT[res ?? ""] ?? res?.toLowerCase();
      return { label: `${acao} ${r ?? ""}`.trim(), tone: res === "CONFIRMADO" ? "ok" : "danger" };
    }
    default:
      return { label: ev.tipo, tone: "neutral", extra: det || undefined };
  }
}

export function originLabel(origem: string, ator?: string | null): string {
  switch (origem) {
    case "teclado":
      return "teclado físico";
    case "botao":
      return "botão físico";
    case "esp":
      return "ESP";
    case "mqtt":
      return "comando remoto";
    case "dashboard":
      return ator ? `dashboard · ${ator}` : "dashboard";
    default:
      return "origem desconhecida";
  }
}

export const ROLE_LABEL: Record<string, string> = {
  owner: "proprietário",
  admin: "administrador",
};

/** Iniciais para o avatar ("bruno.martins" -> "BM"). */
export function initials(name: string): string {
  const parts = name.split(/[\s._-]+/).filter(Boolean);
  const s = parts.length >= 2 ? parts[0][0] + parts[1][0] : name.slice(0, 2);
  return s.toUpperCase();
}
