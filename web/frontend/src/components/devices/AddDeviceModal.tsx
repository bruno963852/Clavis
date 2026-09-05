/**
 * Modal "Adicionar tranca": nome + ID do dispositivo. Ao salvar, a API devolve
 * os segredos (1x); o pai abre o SecretsModal com eles.
 */

import { useState, type FormEvent } from "react";

import { useCreateDevice } from "../../api/hooks";
import type { DeviceCreated } from "../../api/types";
import { Button } from "../ui/Button";
import { Field, Input } from "../ui/Field";
import { Modal } from "../ui/Modal";

const ID_RE = /^[A-Za-z0-9][A-Za-z0-9_-]{2,63}$/;

interface Props {
  open: boolean;
  onClose: () => void;
  onCreated: (d: DeviceCreated) => void;
}

export function AddDeviceModal({ open, onClose, onCreated }: Props) {
  const [name, setName] = useState("");
  const [deviceId, setDeviceId] = useState("tranca-fr10-");
  const [touched, setTouched] = useState(false);
  const create = useCreateDevice();

  const idError = touched && !ID_RE.test(deviceId) ? "Use 3 a 64 caracteres: letras, números, - e _" : null;
  const nameError = touched && name.trim().length === 0 ? "Informe um nome" : null;

  const reset = () => {
    setName("");
    setDeviceId("tranca-fr10-");
    setTouched(false);
    create.reset();
  };

  const close = () => {
    reset();
    onClose();
  };

  const submit = async (e: FormEvent) => {
    e.preventDefault();
    setTouched(true);
    if (!ID_RE.test(deviceId) || name.trim().length === 0) return;
    try {
      const d = await create.mutateAsync({ device_id: deviceId.trim(), name: name.trim() });
      reset();
      onCreated(d);
    } catch {
      /* erro mostrado abaixo via create.error */
    }
  };

  return (
    <Modal
      open={open}
      onClose={close}
      title="Adicionar tranca"
      footer={
        <>
          <Button variant="secondary" onClick={close}>
            Cancelar
          </Button>
          <Button type="submit" form="add-device-form" loading={create.isPending}>
            Adicionar
          </Button>
        </>
      }
    >
      <form id="add-device-form" onSubmit={submit} className="flex flex-col gap-4" noValidate>
        <Field label="Nome" error={nameError}>
          {(id, desc, invalid) => (
            <Input
              id={id}
              aria-describedby={desc}
              invalid={invalid}
              placeholder="Ex.: Entrada principal"
              value={name}
              onChange={(e) => setName(e.target.value)}
              maxLength={120}
              autoComplete="off"
            />
          )}
        </Field>
        <Field label="ID do dispositivo" error={idError} hint={!idError && "O mesmo id será gravado no ESP (mqtt-cred)."}>
          {(id, desc, invalid) => (
            <Input
              id={id}
              mono
              aria-describedby={desc}
              invalid={invalid}
              placeholder="tranca-fr10-____"
              value={deviceId}
              onChange={(e) => setDeviceId(e.target.value)}
              maxLength={64}
              autoComplete="off"
              spellCheck={false}
            />
          )}
        </Field>
        <p className="rounded-md bg-surface-3 px-3.5 py-3 text-sm leading-relaxed text-fg-muted">
          A credencial MQTT e a chave de comando são geradas ao salvar e exibidas{" "}
          <strong className="text-fg">uma única vez</strong> — configure-as no dispositivo pelo console (USB ou BLE).
        </p>
        {create.error && (
          <p className="text-sm text-danger" role="alert">
            {create.error.message}
          </p>
        )}
      </form>
    </Modal>
  );
}
