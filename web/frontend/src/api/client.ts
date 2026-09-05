/**
 * Cliente HTTP minimo para a API Clavis (FastAPI).
 *
 * - Base URL em VITE_API_URL (vazio = mesma origem, atras do proxy).
 * - Token JWT guardado no localStorage e enviado como Bearer.
 * - Erros da API viram ApiError com o `detail` legivel do FastAPI.
 * - Um 401 fora do login dispara o handler registrado pelo AuthProvider
 *   (sessao expirada -> volta ao login), sem cada tela tratar isso.
 */

export const API_URL: string = (import.meta.env.VITE_API_URL ?? "").replace(/\/$/, "");

const TOKEN_KEY = "clavis.token";

export function getToken(): string | null {
  try {
    return localStorage.getItem(TOKEN_KEY);
  } catch {
    return null;
  }
}

export function setToken(token: string | null): void {
  try {
    if (token) localStorage.setItem(TOKEN_KEY, token);
    else localStorage.removeItem(TOKEN_KEY);
  } catch {
    /* storage indisponivel (modo privado): sessao so em memoria */
  }
}

export class ApiError extends Error {
  status: number;
  constructor(status: number, detail: string) {
    super(detail);
    this.name = "ApiError";
    this.status = status;
  }
}

let onUnauthorized: (() => void) | null = null;
export function setUnauthorizedHandler(fn: (() => void) | null): void {
  onUnauthorized = fn;
}

type ApiInit = Omit<RequestInit, "body"> & {
  /** corpo JSON (define Content-Type) */
  json?: unknown;
  /** corpo application/x-www-form-urlencoded (OAuth2 password do login) */
  form?: Record<string, string>;
  body?: BodyInit | null;
};

/** Extrai uma mensagem legivel do corpo de erro do FastAPI. */
async function errorDetail(res: Response): Promise<string> {
  try {
    const data: unknown = await res.json();
    if (data && typeof data === "object" && "detail" in data) {
      const d = (data as { detail: unknown }).detail;
      if (typeof d === "string") return d;
      if (Array.isArray(d)) {
        return d
          .map((x) => (x && typeof x === "object" && "msg" in x ? String((x as { msg: unknown }).msg) : String(x)))
          .join("; ");
      }
    }
  } catch {
    /* corpo nao-JSON */
  }
  return res.statusText || `HTTP ${res.status}`;
}

export async function api<T>(path: string, init: ApiInit = {}): Promise<T> {
  const { json, form, headers: h, ...rest } = init;
  const headers = new Headers(h);
  const token = getToken();
  if (token) headers.set("Authorization", `Bearer ${token}`);

  let body = rest.body ?? null;
  if (json !== undefined) {
    headers.set("Content-Type", "application/json");
    body = JSON.stringify(json);
  } else if (form) {
    body = new URLSearchParams(form);
  }

  let res: Response;
  try {
    res = await fetch(API_URL + path, { ...rest, headers, body });
  } catch {
    throw new ApiError(0, "Sem conexao com o servidor");
  }

  if (res.status === 401 && !path.startsWith("/auth/login")) {
    onUnauthorized?.();
  }
  if (!res.ok) {
    throw new ApiError(res.status, await errorDetail(res));
  }
  if (res.status === 204) return undefined as T;
  return (await res.json()) as T;
}

/** URL do WebSocket de tempo real (mesma origem da API, esquema ws/wss). */
export function wsUrl(token: string): string {
  const base = API_URL || window.location.origin;
  return base.replace(/^http/, "ws") + `/ws?token=${encodeURIComponent(token)}`;
}
