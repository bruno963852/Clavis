/**
 * Modal destrutivo "Remover tranca": exige digitar o nome para confirmar.
 * Remove o cadastro, o historico e a credencial MQTT; a fechadura continua
 * funcionando pelo teclado fisico.
 */

import { TriangleAlert } from "lucide-react";
import { useState } from "react";

import { useDeleteDevice } from "../../api/hooks";
import type { Device } from "../../api/types";
import { Button } from "../ui/Button";
import { Field, Input } from "../ui/Field";
import { Modal } from "../ui/Modal";

interface Props {
  device: Device | null;
  onClose: () => void;
  onDeleted: () => void;
}

export function RemoveDeviceModal({ device, onClose, onDeleted }: Props) {
  const [typed, setTyped] = useState("");
  const del = useDeleteDevice();
  const ok = !!device && typed.trim() === device.name;

  const close = () => {
    setTyped("");
    del.reset();
    onClose();
  };

  const confirm = async () => {
    if (!device || !ok) return;
    try {
      await del.mutateAsync(device.id);
      setTyped("");
      onDeleted();
    } catch {
      /* erro exibido abaixo */
    }
  };

  return (
    <Modal
      open={device !== null}
      onClose={close}
      title="Remover tranca"
      icon={
        <span className="flex h-[38px] w-[38px] items-center justify-center rounded-full bg-danger-subtle text-danger">
          <TriangleAlert className="h-[18px] w-[18px]" />
        </span>
      }
      footer={
        <>
          <Button variant="secondary" onClick={close}>
            Cancelar
          </Button>
          <Button variant="danger" disabled={!ok} loading={del.isPending} onClick={confirm}>
            Remover
          </Button>
        </>
      }
    >
      <p className="text-sm leading-relaxed text-fg-muted">
        Remover <strong className="text-fg">“{device?.name}”</strong>? O histórico de eventos será apagado e a credencial
        MQTT revogada. A tranca continua funcionando pelo teclado físico.
      </p>
      <Field label="Digite o nome da tranca para confirmar">
        {(id) => (
          <Input
            id={id}
            placeholder={device?.name}
            value={typed}
            onChange={(e) => setTyped(e.target.value)}
            onKeyDown={(e) => e.key === "Enter" && confirm()}
            autoComplete="off"
          />
        )}
      </Field>
      {del.error && (
        <p className="text-sm text-danger" role="alert">
          {del.error.message}
        </p>
      )}
    </Modal>
  );
}
