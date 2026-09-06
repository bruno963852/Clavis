/**
 * Tipos do contrato da API (espelham web/backend/app/schemas.py) e das
 * mensagens do WebSocket (app/mqtt.py -> process_message).
 */

export type Availability = "online" | "offline";
export type LockState = "LOCKED" | "UNLOCKED";
export type Role = "owner" | "admin";

export interface Device {
  id: number;
  device_id: string;
  name: string;
  availability: Availability;
  state: LockState | null;
  rssi: number | null;
  firmware: string | null;
  last_seen_at: string | null;
  created_at: string;
}

/** Retorno SO da criacao: segredos em claro, exibidos uma unica vez. */
export interface DeviceCreated extends Device {
  mqtt_secret: string;
  cmd_key: string;
}

export interface CmdKeyOut {
  device_id: string;
  cmd_key: string;
}

/** Operacoes do canal de configuracao (espelham app/schemas.py e cfg_handler.c). */
export type CfgOp =
  | "user-add"
  | "visit-add"
  | "admin-set"
  | "user-del"
  | "visit-del"
  | "user-del-all"
  | "visit-del-all"
  | "travauto"
  | "volume"
  | "tempo"
  | "tempo-default"
  | "reset";

export interface CfgCommand {
  op: CfgOp;
  /** exatamente 6 digitos (a FR10 descarta em silencio outros tamanhos) */
  senha?: string;
  pos?: number;
  ativar?: boolean;
  passos?: number;
  nome?: string;
  ms?: number;
  default?: boolean;
}

/** Quantos lugares de senha a FR10 tem, por tipo. */
export const SLOTS = [1, 2, 3, 4] as const;

export interface LockEvent {
  id: number;
  tipo: string;
  origem: string;
  detalhe: string | null;
  ator: string | null;
  ts: string;
}

export interface User {
  id: number;
  username: string;
  role: Role;
  created_at: string;
  last_login_at: string | null;
}

export interface Token {
  access_token: string;
  token_type: string;
}

export type WsMessage =
  | {
      kind: "device";
      device_id: string;
      availability: Availability;
      state: LockState | null;
      rssi: number | null;
      firmware: string | null;
      last_seen_at: string;
    }
  | {
      kind: "event";
      device_id: string;
      event: { id: number; tipo: string; origem: string; detalhe: string | null; ts: string };
    };
