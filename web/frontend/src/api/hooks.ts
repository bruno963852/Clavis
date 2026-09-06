/**
 * Hooks de dados (TanStack Query) sobre a API Clavis.
 *
 * Chaves: ["devices"] (lista) > ["devices", pk] (detalhe) > ["devices", pk,
 * "events"] (historico). O WebSocket (realtime/useRealtime.ts) atualiza essas
 * mesmas chaves no cache, entao a UI reflete a tranca real sem polling; as
 * mutacoes so invalidam o que a API muda de forma sincrona.
 */

import { useMutation, useQuery, useQueryClient } from "@tanstack/react-query";

import { api } from "./client";
import type { CfgCommand, CmdKeyOut, Device, DeviceCreated, LockEvent, User } from "./types";

export const keys = {
  devices: ["devices"] as const,
  device: (pk: number) => ["devices", pk] as const,
  events: (pk: number) => ["devices", pk, "events"] as const,
  me: ["me"] as const,
  admins: ["admins"] as const,
};

// --- Trancas -----------------------------------------------------------

export function useDevices() {
  return useQuery({
    queryKey: keys.devices,
    queryFn: () => api<Device[]>("/devices"),
    // fallback caso o WebSocket caia: a lista se atualiza sozinha de vez em quando
    refetchInterval: 60_000,
  });
}

export function useDevice(pk: number) {
  const qc = useQueryClient();
  return useQuery({
    queryKey: keys.device(pk),
    queryFn: () => api<Device>(`/devices/${pk}`),
    // mostra na hora o que a lista ja tem enquanto o detalhe carrega
    placeholderData: () => qc.getQueryData<Device[]>(keys.devices)?.find((d) => d.id === pk),
  });
}

export function useEvents(pk: number, limit = 50) {
  return useQuery({
    queryKey: keys.events(pk),
    queryFn: () => api<LockEvent[]>(`/devices/${pk}/events?limit=${limit}`),
  });
}

export function useCreateDevice() {
  const qc = useQueryClient();
  return useMutation({
    mutationFn: (body: { device_id: string; name: string }) =>
      api<DeviceCreated>("/devices", { method: "POST", json: body }),
    onSuccess: () => qc.invalidateQueries({ queryKey: keys.devices }),
  });
}

export function useRenameDevice(pk: number) {
  const qc = useQueryClient();
  return useMutation({
    mutationFn: (name: string) => api<Device>(`/devices/${pk}`, { method: "PATCH", json: { name } }),
    onSuccess: (dev) => {
      qc.setQueryData<Device>(keys.device(pk), dev);
      qc.setQueryData<Device[]>(keys.devices, (old) => old?.map((d) => (d.id === pk ? dev : d)));
    },
  });
}

export function useDeleteDevice() {
  const qc = useQueryClient();
  return useMutation({
    mutationFn: (pk: number) => api<void>(`/devices/${pk}`, { method: "DELETE" }),
    onSuccess: () => qc.invalidateQueries({ queryKey: keys.devices }),
  });
}

export function useRotateCmdKey(pk: number) {
  return useMutation({
    mutationFn: () => api<CmdKeyOut>(`/devices/${pk}/rotate-cmd-key`, { method: "POST" }),
  });
}

/** Envia LOCK/UNLOCK. A confirmacao real chega depois pelo WebSocket (sensor). */
export function useSendCommand(pk: number) {
  const qc = useQueryClient();
  return useMutation({
    mutationFn: (cmd: "lock" | "unlock") =>
      api<{ status: string; comando: string }>(`/devices/${pk}/${cmd}`, { method: "POST" }),
    // o proprio comando vira um evento de auditoria (origem dashboard), gravado
    // pela API e NAO transmitido pelo WS -> recarrega o historico
    onSuccess: () => qc.invalidateQueries({ queryKey: keys.events(pk) }),
  });
}

/** Envia uma operacao de configuracao. O resultado real chega depois, como
 * evento CFG_OK/CFG_FALHOU (ver useCfgAction). */
export function useSendCfg(pk: number) {
  const qc = useQueryClient();
  return useMutation({
    mutationFn: (body: CfgCommand) =>
      api<{ status: string; op: string }>(`/devices/${pk}/cfg`, { method: "POST", json: body }),
    onSuccess: () => qc.invalidateQueries({ queryKey: keys.events(pk) }),
  });
}

// --- Conta / administradores ------------------------------------------

export function useMe(enabled: boolean) {
  return useQuery({
    queryKey: keys.me,
    queryFn: () => api<User>("/auth/me"),
    enabled,
    staleTime: 5 * 60_000,
    retry: false,
  });
}

export function useAdmins() {
  return useQuery({ queryKey: keys.admins, queryFn: () => api<User[]>("/auth/admins") });
}

export function useCreateAdmin() {
  const qc = useQueryClient();
  return useMutation({
    mutationFn: (body: { username: string; password: string; role: "owner" | "admin" }) =>
      api<User>("/auth/admins", { method: "POST", json: body }),
    onSuccess: () => qc.invalidateQueries({ queryKey: keys.admins }),
  });
}

export function useChangePassword() {
  return useMutation({
    mutationFn: (body: { senha_atual: string; nova_senha: string }) =>
      api<void>("/auth/password", { method: "POST", json: body }),
  });
}
