/**
 * Detalhe da tranca: estado (hero) + acoes abrir/trancar com confirmacao pelo
 * sensor, historico de eventos (tempo real), conexao (MQTT/RSSI/firmware/id),
 * provisionamento (rotacao da chave de comando) e remocao.
 *
 * Fora daqui, por enquanto: gestao de senhas/tempos/reset via `cfg` - a API ja
 * publica em cfg/set, mas o firmware ainda nao consome; entra quando consumir.
 */

import { ChevronRight, CircleAlert, KeyRound, Lock, LockOpen, Pencil, RefreshCw, Trash, WifiOff } from "lucide-react";
import { useState, type FormEvent } from "react";
import { Link, Navigate, useNavigate, useParams } from "react-router-dom";

import { useDevice, useEvents, useRenameDevice, useRotateCmdKey } from "../api/hooks";
import type { Device } from "../api/types";
import { EventList } from "../components/devices/EventList";
import { MaintenanceCard } from "../components/devices/MaintenanceCard";
import { PasswordsCard } from "../components/devices/PasswordsCard";
import { RemoveDeviceModal } from "../components/devices/RemoveDeviceModal";
import { SecretsModal } from "../components/devices/SecretsModal";
import { useLockAction } from "../components/devices/useLockAction";
import { Pill, StatusBadge } from "../components/ui/Badge";
import { Button } from "../components/ui/Button";
import { Card, Row } from "../components/ui/Card";
import { Field, Input } from "../components/ui/Field";
import { Modal } from "../components/ui/Modal";
import { useToast } from "../components/ui/Toast";
import { cx } from "../lib/cx";
import { deviceStatus, fmtFull, fmtRelative, fmtRssi, fmtWhen, parseTs } from "../lib/format";

export function DeviceDetailPage() {
  const params = useParams();
  const pk = Number(params.id);
  if (!Number.isInteger(pk)) return <Navigate to="/" replace />;
  return <Detail pk={pk} />;
}

function Detail({ pk }: { pk: number }) {
  const navigate = useNavigate();
  const dev = useDevice(pk);
  const events = useEvents(pk);

  if (dev.isPending) {
    return <p className="text-sm text-fg-subtle">Carregando…</p>;
  }
  if (dev.isError) {
    const notFound = "status" in dev.error && (dev.error as { status?: number }).status === 404;
    return (
      <div className="flex flex-col items-start gap-3">
        <p className="text-sm text-danger">{notFound ? "Tranca não encontrada." : dev.error.message}</p>
        <Button variant="secondary" onClick={() => navigate("/")}>
          Voltar às trancas
        </Button>
      </div>
    );
  }
  return <DetailView device={dev.data} events={events.data} eventsLoading={events.isPending} onRefresh={() => events.refetch()} />;
}

interface ViewProps {
  device: Device;
  events: ReturnType<typeof useEvents>["data"];
  eventsLoading: boolean;
  onRefresh: () => void;
}

function DetailView({ device, events, eventsLoading, onRefresh }: ViewProps) {
  const navigate = useNavigate();
  const toast = useToast();
  const status = deviceStatus(device);
  const { run, pending, sending } = useLockAction(device);
  const [removing, setRemoving] = useState(false);
  const [renaming, setRenaming] = useState(false);
  const [rotateAsk, setRotateAsk] = useState(false);
  const [newKey, setNewKey] = useState<string | null>(null);
  const rotate = useRotateCmdKey(device.id);

  const seen = parseTs(device.last_seen_at);
  const offline = status === "offline";
  const busy = sending || pending !== null;

  const hero =
    status === "locked"
      ? { icon: <Lock className="h-[26px] w-[26px]" />, cls: "bg-ok-subtle text-ok", title: "Porta trancada" }
      : status === "unlocked"
        ? { icon: <LockOpen className="h-[26px] w-[26px]" />, cls: "bg-warn-subtle text-warn", title: "Porta destrancada" }
        : status === "offline"
          ? { icon: <WifiOff className="h-[26px] w-[26px]" />, cls: "bg-offline-subtle text-offline", title: "Tranca offline" }
          : /* nunca um cadeado aqui: o icone nao pode sugerir um estado que a UI nao conhece */
            { icon: <CircleAlert className="h-[26px] w-[26px]" />, cls: "bg-offline-subtle text-fg-muted", title: "Estado desconhecido" };

  /* A acao segue o ULTIMO estado conhecido (device.state), nao o status: offline
   * mantem o estado anterior, entao o rotulo do botao desabilitado continua
   * coerente com a porta. Sem estado nenhum, nao ha direcao a inferir. */
  const conhecido = device.state;

  const doRotate = async () => {
    try {
      const r = await rotate.mutateAsync();
      setRotateAsk(false);
      setNewKey(r.cmd_key);
    } catch (e) {
      toast.push({ tone: "danger", title: "Falha ao rotacionar", description: e instanceof Error ? e.message : String(e) });
    }
  };

  return (
    <div className="flex flex-col gap-5">
      <header className="flex flex-col gap-2">
        <nav className="flex items-center gap-1 text-sm text-fg-subtle" aria-label="Trilha">
          <Link to="/" className="hover:text-fg clv-transition">
            Trancas
          </Link>
          <ChevronRight className="h-3.5 w-3.5 text-border-strong" aria-hidden />
          <span className="truncate">{device.name}</span>
        </nav>
        <div className="flex flex-wrap items-center justify-between gap-3">
          <div className="flex min-w-0 items-center gap-3.5">
            <h1 className="truncate text-2xl font-bold">{device.name}</h1>
            <button
              type="button"
              onClick={() => setRenaming(true)}
              aria-label="Renomear tranca"
              title="Renomear"
              className="rounded-sm p-1.5 text-fg-subtle hover:bg-surface-3 hover:text-fg clv-transition"
            >
              <Pencil className="h-4 w-4" />
            </button>
            <StatusBadge status={status} size="md" />
          </div>
          <Button
            variant="ghost"
            size="sm"
            className="text-danger hover:bg-danger-subtle"
            icon={<Trash className="h-4 w-4" />}
            onClick={() => setRemoving(true)}
          >
            Remover tranca
          </Button>
        </div>
      </header>

      <div className="grid items-start gap-5 lg:grid-cols-[minmax(0,1fr)_380px]">
        <div className="flex flex-col gap-5">
          <Card className="gap-5">
            <div className="flex items-center gap-4">
              <div className={cx("flex h-14 w-14 shrink-0 items-center justify-center rounded-full", hero.cls)}>
                {hero.icon}
              </div>
              <div className="flex min-w-0 flex-col gap-0.5">
                <p className="text-xl font-bold">{hero.title}</p>
                <p className="font-mono text-sm text-fg-muted">
                  {seen ? `atualizado ${fmtWhen(seen)} · ${fmtRelative(seen)}` : "nenhum contato ainda"}
                </p>
              </div>
            </div>
            {conhecido === null ? (
              /* Sem estado, a UI NAO adivinha a direcao (e uma fechadura): oferece
               * as duas acoes explicitamente e o sensor confirma o que aconteceu. */
              <div className="flex flex-col gap-2.5">
                <div className="flex flex-wrap gap-2.5">
                  <Button
                    variant="secondary"
                    icon={<LockOpen className="h-[18px] w-[18px]" />}
                    disabled={offline || busy}
                    loading={pending === "UNLOCKED"}
                    onClick={() => run("unlock")}
                  >
                    {pending === "UNLOCKED" ? "Abrindo…" : "Abrir"}
                  </Button>
                  <Button
                    variant="secondary"
                    icon={<Lock className="h-[18px] w-[18px]" />}
                    disabled={offline || busy}
                    loading={pending === "LOCKED"}
                    onClick={() => run("lock")}
                  >
                    {pending === "LOCKED" ? "Trancando…" : "Trancar"}
                  </Button>
                </div>
                <p className={cx("text-xs", offline ? "text-offline" : "text-warn")}>
                  {offline
                    ? "A tranca nunca informou o sensor e está offline: comandos indisponíveis."
                    : "A tranca está online mas ainda não informou o sensor. Escolha a ação; o estado real aparece assim que o sensor responder."}
                </p>
              </div>
            ) : (
              <div className="flex flex-wrap items-center gap-3">
                <Button
                  icon={
                    conhecido === "LOCKED" ? <LockOpen className="h-[18px] w-[18px]" /> : <Lock className="h-[18px] w-[18px]" />
                  }
                  disabled={offline || busy}
                  loading={busy}
                  onClick={() => run(conhecido === "LOCKED" ? "unlock" : "lock")}
                  className="min-w-[140px]"
                >
                  {pending === "UNLOCKED"
                    ? "Abrindo…"
                    : pending === "LOCKED"
                      ? "Trancando…"
                      : conhecido === "LOCKED"
                        ? "Abrir"
                        : "Trancar"}
                </Button>
                {offline && <span className="text-xs text-offline">Tranca offline: comandos indisponíveis.</span>}
              </div>
            )}
            <p className="text-xs text-fg-subtle">
              Toda operação é confirmada pelo sensor da lingueta antes de aparecer como concluída. O comando vai assinado
              (anti-replay) e só é executado se a tranca validar a assinatura.
            </p>
          </Card>

          <PasswordsCard pk={device.id} desabilitado={offline} />

          <Card
            title="Eventos"
            action={
              <Button
                variant="ghost"
                size="sm"
                icon={<RefreshCw className={cx("h-4 w-4", eventsLoading && "animate-spin")} />}
                onClick={onRefresh}
                aria-label="Atualizar eventos"
              >
                Atualizar
              </Button>
            }
          >
            <EventList events={events} loading={eventsLoading} />
          </Card>
        </div>

        <div className="flex flex-col gap-5">
          <Card dense title="Conexão" className="gap-3">
            <Row label="MQTT">
              <Pill tone={offline ? "neutral" : "ok"}>{offline ? "Offline" : "Online"}</Pill>
            </Row>
            <Row label="Sinal Wi‑Fi">
              <span className="font-mono text-sm">{offline ? "—" : fmtRssi(device.rssi)}</span>
            </Row>
            <Row label="Firmware">
              <span className="font-mono text-sm">{device.firmware ?? "—"}</span>
            </Row>
            <Row label="Dispositivo">
              <span className="font-mono text-sm">{device.device_id}</span>
            </Row>
            <Row label="Último contato">
              <span className="font-mono text-sm" title={seen ? fmtFull(seen) : undefined}>
                {seen ? fmtWhen(seen) : "—"}
              </span>
            </Row>
            <Row label="Cadastrada em">
              <span className="font-mono text-sm">
                {(() => {
                  const c = parseTs(device.created_at);
                  return c ? fmtFull(c) : "—";
                })()}
              </span>
            </Row>
          </Card>

          <Card dense title="Provisionamento" className="gap-3">
            <p className="text-sm leading-relaxed text-fg-muted">
              A chave de comando assina cada abrir/trancar. Gere uma nova se ela vazou ou ao reprovisionar o ESP; a antiga
              deixa de valer na hora.
            </p>
            <div className="flex items-center justify-between gap-3">
              <span className="text-sm">Chave de comando</span>
              <Button
                variant="secondary"
                size="sm"
                icon={<KeyRound className="h-4 w-4" />}
                onClick={() => setRotateAsk(true)}
              >
                Rotacionar
              </Button>
            </div>
          </Card>

          <MaintenanceCard pk={device.id} desabilitado={offline} />
        </div>
      </div>

      <RenameModal device={device} open={renaming} onClose={() => setRenaming(false)} />

      <RemoveDeviceModal
        device={removing ? device : null}
        onClose={() => setRemoving(false)}
        onDeleted={() => {
          setRemoving(false);
          toast.push({ tone: "neutral", title: `${device.name} removida` });
          navigate("/", { replace: true });
        }}
      />

      <Modal
        open={rotateAsk}
        onClose={() => setRotateAsk(false)}
        title="Rotacionar chave de comando"
        icon={
          <span className="flex h-[38px] w-[38px] items-center justify-center rounded-full bg-warn-subtle text-warn">
            <KeyRound className="h-[18px] w-[18px]" />
          </span>
        }
        footer={
          <>
            <Button variant="secondary" onClick={() => setRotateAsk(false)}>
              Cancelar
            </Button>
            <Button loading={rotate.isPending} onClick={doRotate}>
              Gerar nova chave
            </Button>
          </>
        }
      >
        <p className="text-sm leading-relaxed text-fg-muted">
          A partir de agora os comandos remotos para <strong className="text-fg">{device.name}</strong> só funcionam depois
          que o ESP for reprovisionado com a nova chave (<span className="font-mono">mqtt-cred</span> + <span className="font-mono">reboot</span>). Até lá, a
          tranca recusa abrir/trancar pelo dashboard — o teclado físico não é afetado.
        </p>
      </Modal>

      {newKey && (
        <SecretsModal open onClose={() => setNewKey(null)} deviceId={device.device_id} cmdKey={newKey} />
      )}
    </div>
  );
}

function RenameModal({ device, open, onClose }: { device: Device; open: boolean; onClose: () => void }) {
  const [name, setName] = useState(device.name);
  const rename = useRenameDevice(device.id);
  const toast = useToast();

  const submit = async (e: FormEvent) => {
    e.preventDefault();
    const n = name.trim();
    if (!n || n === device.name) return onClose();
    try {
      await rename.mutateAsync(n);
      toast.push({ tone: "ok", title: "Nome atualizado" });
      onClose();
    } catch (err) {
      toast.push({ tone: "danger", title: "Não foi possível renomear", description: err instanceof Error ? err.message : String(err) });
    }
  };

  return (
    <Modal
      open={open}
      onClose={onClose}
      title="Renomear tranca"
      footer={
        <>
          <Button variant="secondary" onClick={onClose}>
            Cancelar
          </Button>
          <Button type="submit" form="rename-form" loading={rename.isPending} disabled={!name.trim()}>
            Salvar
          </Button>
        </>
      }
    >
      <form id="rename-form" onSubmit={submit} noValidate>
        <Field label="Nome">
          {(id) => <Input id={id} value={name} onChange={(e) => setName(e.target.value)} maxLength={120} autoComplete="off" />}
        </Field>
      </form>
    </Modal>
  );
}
