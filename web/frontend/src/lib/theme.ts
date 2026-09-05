/**
 * Tema claro/escuro do design system: dark-first (tokens em :root), claro via
 * [data-theme="light"] no <html>. Preferencia persistida no localStorage.
 */

import { useCallback, useEffect, useState } from "react";

export type Theme = "dark" | "light";
const KEY = "clavis.theme";

function readTheme(): Theme {
  try {
    const v = localStorage.getItem(KEY);
    if (v === "light" || v === "dark") return v;
  } catch {
    /* sem storage */
  }
  return "dark";
}

export function applyTheme(theme: Theme): void {
  document.documentElement.dataset.theme = theme;
}

export function useTheme(): [Theme, () => void] {
  const [theme, setTheme] = useState<Theme>(readTheme);

  useEffect(() => {
    applyTheme(theme);
    try {
      localStorage.setItem(KEY, theme);
    } catch {
      /* ignora */
    }
  }, [theme]);

  const toggle = useCallback(() => setTheme((t) => (t === "dark" ? "light" : "dark")), []);
  return [theme, toggle];
}
