/**
 * Acao abrir/trancar com confirmacao REAL: o POST so envia o comando (202); o
 * resultado chega pelo WebSocket quando o sensor da lingueta muda o `state`.
 * Enquanto isso o botao fica "aguardando". Sem confirmacao em CONFIRM_TIMEOUT_MS
 * (tranca offline, comando recusado pelo anti-replay, porta emperrada...) avisa
 * - nunca marca como feito o que o sensor nao confirmou.
 */

import { useCallback, useEffect, useRef, useState } from "react";

import { useSendCommand } from "../../api/hooks";
import type { Device, LockState } from "../../api/types";
import { useToast } from "../ui/Toast";

const CONFIRM_TIMEOUT_MS = 15_000;

export type LockCommand = "lock" | "unlock";

export function useLockAction(device: Device) {
  const toast = useToast();
  const send = useSendCommand(device.id);
  const [pending, setPending] = useState<LockState | null>(null);
  const pendingRef = useRef<LockState | null>(null);
  const timer = useRef<number>();

  const clear = useCallback(() => {
    window.clearTimeout(timer.current);
    pendingRef.current = null;
    setPending(null);
  }, []);

  // confirmacao: o estado real (via WS) alcancou o alvo
  useEffect(() => {
    const target = pendingRef.current;
    if (target && device.state === target) {
      clear();
      toast.push({
        tone: "ok",
        title: target === "LOCKED" ? `${device.name} trancada` : `${device.name} destrancada`,
        description: "Confirmado pelo sensor da lingueta.",
      });
    }
  }, [device.state, device.name, clear, toast]);

  useEffect(() => () => window.clearTimeout(timer.current), []);

  const run = useCallback(
    async (cmd: LockCommand) => {
      const target: LockState = cmd === "lock" ? "LOCKED" : "UNLOCKED";
      try {
        await send.mutateAsync(cmd);
      } catch (e) {
        toast.push({
          tone: "danger",
          title: "Comando não enviado",
          description: e instanceof Error ? e.message : String(e),
        });
        return;
      }
      pendingRef.current = target;
      setPending(target);
      window.clearTimeout(timer.current);
      timer.current = window.setTimeout(() => {
        if (pendingRef.current !== target) return;
        clear();
        toast.push({
          tone: "warn",
          title: "Sem confirmação da tranca",
          description: `${device.name} não confirmou ${cmd === "lock" ? "o trancamento" : "a abertura"} em 15 s. Veja o histórico de eventos.`,
        });
      }, CONFIRM_TIMEOUT_MS);
    },
    [send, toast, device.name, clear],
  );

  return {
    run,
    /** estado que estamos esperando o sensor confirmar */
    pending,
    sending: send.isPending,
    busy: send.isPending || pending !== null,
  };
}
