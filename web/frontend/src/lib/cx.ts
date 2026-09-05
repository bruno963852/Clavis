/** Junta classes condicionais (substitui clsx sem dependencia). */
export function cx(...parts: Array<string | false | null | undefined>): string {
  return parts.filter(Boolean).join(" ");
}
