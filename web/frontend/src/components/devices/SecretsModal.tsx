/**
 * Exibe os segredos de provisionamento UMA unica vez (cadastro ou rotacao da
 * chave): credencial MQTT e/ou cmd_key, com copiar, e os comandos prontos para
 * colar no console do ESP (USB ou BLE). Travado: so fecha pelo botao.
 */

import { Check, Copy, KeyRound } from "lucide-react";

import { useCopy } from "../../lib/useCopy";
import { Button } from "../ui/Button";
import { Modal } from "../ui/Modal";

interface Props {
  open: boolean;
  onClose: () => void;
  deviceId: string;
  mqttSecret?: string;
  cmdKey: string;
}

function SecretRow({ label, value }: { label: string; value: string }) {
  const [copied, copy] = useCopy();
  return (
    <div className="flex flex-col gap-1.5">
      <span className="text-xs font-medium text-fg-muted">{label}</span>
      <div className="flex items-center gap-2">
        <code className="min-w-0 flex-1 truncate rounded-sm border border-border bg-surface-1 px-3 py-2 font-mono text-sm">
          {value}
        </code>
        <Button
          variant="secondary"
          size="sm"
          onClick={() => copy(value)}
          icon={copied ? <Check className="h-4 w-4 text-ok" /> : <Copy className="h-4 w-4" />}
          aria-label={`Copiar ${label}`}
        >
          {copied ? "Copiado" : "Copiar"}
        </Button>
      </div>
    </div>
  );
}

export function SecretsModal({ open, onClose, deviceId, mqttSecret, cmdKey }: Props) {
  const [copiedAll, copyAll] = useCopy();
  const consoleCmds = mqttSecret
    ? `mqtt-broker <host-do-broker> 1883\nmqtt-cred ${deviceId} ${mqttSecret} ${cmdKey}\nreboot`
    : `mqtt-cred ${deviceId} <mqtt_secret-guardado-no-cadastro> ${cmdKey}\nreboot`;

  return (
    <Modal
      open={open}
      onClose={onClose}
      locked
      wide
      title={mqttSecret ? "Credenciais da tranca" : "Nova chave de comando"}
      icon={
        <span className="flex h-[38px] w-[38px] items-center justify-center rounded-full bg-accent-subtle text-accent-hover">
          <KeyRound className="h-[18px] w-[18px]" />
        </span>
      }
      footer={
        <Button onClick={onClose}>Já guardei, fechar</Button>
      }
    >
      <p className="rounded-md bg-warn-subtle px-3.5 py-3 text-sm text-warn">
        Estes valores são exibidos <strong>uma única vez</strong>. Guarde-os antes de fechar; depois só é possível gerar
        novos (o que exige reprovisionar o ESP).
      </p>
      <SecretRow label="ID do dispositivo" value={deviceId} />
      {mqttSecret && <SecretRow label="Segredo MQTT (mqtt_secret)" value={mqttSecret} />}
      <SecretRow label="Chave de comando (cmd_key)" value={cmdKey} />
      <div className="flex flex-col gap-1.5">
        <div className="flex items-center justify-between">
          <span className="text-xs font-medium text-fg-muted">No console do ESP (USB ou BLE)</span>
          <button
            type="button"
            onClick={() => copyAll(consoleCmds)}
            className="text-xs font-semibold text-accent-hover hover:underline"
          >
            {copiedAll ? "copiado" : "copiar comandos"}
          </button>
        </div>
        <pre className="overflow-x-auto rounded-sm border border-border bg-surface-1 p-3 font-mono text-xs leading-relaxed text-fg-muted">
          {consoleCmds}
        </pre>
        {!mqttSecret && (
          <p className="text-xs text-fg-subtle">
            O comando <span className="font-mono">mqtt-cred</span> grava os três valores juntos: informe o mesmo segredo MQTT
            guardado no cadastro da tranca.
          </p>
        )}
      </div>
    </Modal>
  );
}
