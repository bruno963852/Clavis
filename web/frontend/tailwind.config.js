/**
 * Clavis — tema Tailwind mapeado aos design tokens (web/frontend/src/styles/tokens.css).
 * As cores apontam para var(--clv-*), então as utilities já trocam de tema
 * sozinhas (dark-first no :root, claro em [data-theme="light"]).
 *
 * Observação: como os valores são var(...), os modificadores de opacidade
 * (ex.: bg-accent/50) não se aplicam; para transparências use os tokens
 * dedicados (bg-accent-subtle, bg-ok-subtle, ...).
 */
/** @type {import('tailwindcss').Config} */
export default {
  content: ["./index.html", "./src/**/*.{ts,tsx}"],
  theme: {
    extend: {
      colors: {
        bg: "var(--clv-bg)",
        surface: {
          1: "var(--clv-surface-1)",
          2: "var(--clv-surface-2)",
          3: "var(--clv-surface-3)",
        },
        border: {
          DEFAULT: "var(--clv-border)",
          strong: "var(--clv-border-strong)",
        },
        fg: {
          DEFAULT: "var(--clv-text)",
          muted: "var(--clv-text-muted)",
          subtle: "var(--clv-text-subtle)",
        },
        accent: {
          DEFAULT: "var(--clv-accent)",
          hover: "var(--clv-accent-hover)",
          press: "var(--clv-accent-press)",
          fg: "var(--clv-accent-fg)",
          subtle: "var(--clv-accent-subtle)",
        },
        ring: "var(--clv-ring)",
        ok: { DEFAULT: "var(--clv-ok)", subtle: "var(--clv-ok-subtle)" },
        warn: { DEFAULT: "var(--clv-warn)", subtle: "var(--clv-warn-subtle)" },
        danger: { DEFAULT: "var(--clv-danger)", subtle: "var(--clv-danger-subtle)" },
        offline: { DEFAULT: "var(--clv-offline)", subtle: "var(--clv-offline-subtle)" },
      },
      fontFamily: {
        sans: "var(--clv-font-sans)",
        mono: "var(--clv-font-mono)",
      },
      // escala tipografica do design system (12/13/15/18/22/28); `base` (16)
      // continua o do Tailwind para compatibilidade
      fontSize: {
        xs: ["var(--clv-text-xs)", { lineHeight: "1.5" }],
        sm: ["var(--clv-text-sm)", { lineHeight: "1.5" }],
        md: ["var(--clv-text-md)", { lineHeight: "1.5" }],
        lg: ["var(--clv-text-lg)", { lineHeight: "1.4" }],
        xl: ["var(--clv-text-xl)", { lineHeight: "1.3" }],
        "2xl": ["var(--clv-text-2xl)", { lineHeight: "1.2" }],
      },
      transitionDuration: {
        fast: "var(--clv-dur-fast)",
        base: "var(--clv-dur-base)",
        slow: "var(--clv-dur-slow)",
      },
      borderRadius: {
        sm: "var(--clv-radius-sm)",
        md: "var(--clv-radius-md)",
        lg: "var(--clv-radius-lg)",
        xl: "var(--clv-radius-xl)",
        full: "var(--clv-radius-full)",
      },
      boxShadow: {
        1: "var(--clv-shadow-1)",
        2: "var(--clv-shadow-2)",
        3: "var(--clv-shadow-3)",
        glow: "var(--clv-glow-accent)",
      },
      ringColor: {
        DEFAULT: "var(--clv-ring)",
      },
      transitionTimingFunction: {
        clv: "var(--clv-ease)",
      },
    },
  },
  plugins: [],
};
