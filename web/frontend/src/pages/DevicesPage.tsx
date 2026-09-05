/**
 * Dashboard: resumo por status, grade de cards das trancas (tempo real via WS)
 * e cadastro de nova tranca (modal -> segredos exibidos 1x).
 */

import { Plus } from "lucide-react";
import { useMemo, useState } from "react";

import { useDevices } from "../api/hooks";
import type { DeviceCreated } from "../api/types";
import { AddDeviceModal } from "../components/devices/AddDeviceModal";
import { DeviceCard } from "../components/devices/DeviceCard";
import { SecretsModal } from "../components/devices/SecretsModal";
import { Pill } from "../components/ui/Badge";
import { Button } from "../components/ui/Button";
import { deviceStatus } from "../lib/format";

function plural(n: number, s: string, p: string): string {
  return `${n} ${n === 1 ? s : p}`;
}

export function DevicesPage() {
  const devices = useDevices();
  const [adding, setAdding] = useState(false);
  const [created, setCreated] = useState<DeviceCreated | null>(null);

  const counts = useMemo(() => {
    const c = { locked: 0, unlocked: 0, offline: 0, unknown: 0 };
    for (const d of devices.data ?? []) c[deviceStatus(d)]++;
    return c;
  }, [devices.data]);

  return (
    <div className="flex flex-col gap-6">
      <header className="flex flex-wrap items-start justify-between gap-4">
        <div className="flex flex-col gap-2.5">
          <h1 className="text-2xl font-bold">Trancas</h1>
          {devices.data && devices.data.length > 0 && (
            <div className="flex flex-wrap gap-2">
              {counts.locked > 0 && <Pill tone="ok">{plural(counts.locked, "trancada", "trancadas")}</Pill>}
              {counts.unlocked > 0 && (
                <Pill tone="warn">{plural(counts.unlocked, "destrancada", "destrancadas")}</Pill>
              )}
              {counts.offline > 0 && <Pill tone="neutral">{plural(counts.offline, "offline", "offline")}</Pill>}
              {counts.unknown > 0 && (
                <Pill tone="neutral">{plural(counts.unknown, "sem estado", "sem estado")}</Pill>
              )}
            </div>
          )}
        </div>
        <Button icon={<Plus className="h-4 w-4" />} onClick={() => setAdding(true)}>
          Adicionar tranca
        </Button>
      </header>

      {devices.isPending ? (
        <div className="grid gap-5 sm:grid-cols-2 xl:grid-cols-3" aria-busy>
          {[0, 1, 2].map((i) => (
            <div key={i} className="h-[150px] animate-pulse rounded-lg border border-border bg-surface-2" />
          ))}
        </div>
      ) : devices.isError ? (
        <div className="rounded-lg border border-border bg-surface-2 p-8 text-center">
          <p className="text-sm text-danger">Não foi possível carregar as trancas: {devices.error.message}</p>
          <Button variant="secondary" className="mt-4" onClick={() => devices.refetch()}>
            Tentar de novo
          </Button>
        </div>
      ) : devices.data.length === 0 ? (
        <div className="flex flex-col items-center gap-3 rounded-lg border border-dashed border-border-strong bg-surface-1 px-6 py-14 text-center">
          <p className="text-lg font-semibold">Nenhuma tranca cadastrada</p>
          <p className="max-w-md text-sm text-fg-muted">
            Cadastre a primeira tranca para receber as credenciais que serão gravadas no ESP32 pelo console.
          </p>
          <Button icon={<Plus className="h-4 w-4" />} onClick={() => setAdding(true)} className="mt-2">
            Adicionar tranca
          </Button>
        </div>
      ) : (
        <div className="grid gap-5 sm:grid-cols-2 xl:grid-cols-3">
          {devices.data.map((d) => (
            <DeviceCard key={d.id} device={d} />
          ))}
        </div>
      )}

      <AddDeviceModal
        open={adding}
        onClose={() => setAdding(false)}
        onCreated={(d) => {
          setAdding(false);
          setCreated(d);
        }}
      />
      {created && (
        <SecretsModal
          open
          onClose={() => setCreated(null)}
          deviceId={created.device_id}
          mqttSecret={created.mqtt_secret}
          cmdKey={created.cmd_key}
        />
      )}
    </div>
  );
}
