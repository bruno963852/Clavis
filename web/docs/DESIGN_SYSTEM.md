# Clavis — Design System

Design system do **dashboard Clavis** (front-end em [../web/frontend](../frontend)).
Fonte da verdade dos tokens: [../web/frontend/src/styles/tokens.css](../frontend/src/styles/tokens.css).

- **Nome:** Clavis (latim, "chave").
- **Personalidade:** discreto, preciso, moderno, sóbrio — transmite **confiança e
  segurança** à primeira vista. Nada de tom brincalhão.
- **Estética:** **dark-first "sala de controle"** — foco no estado das trancas,
  alto contraste, superfícies escuras. Tema claro também suportado.
- **Acento:** **índigo/violeta** (inteligência/tecnologia).
- **Palavras-chave:** claro · seguro · conectado · preciso.

## Cores

Tokens em `tokens.css` (prefixo `--clv-`). Tema padrão = escuro; `[data-theme="light"]`
troca para claro. Nunca usar hex solto no código — sempre o token.

### Superfícies e texto (escuro)

| Token | Valor | Uso |
|-------|-------|-----|
| `--clv-bg` | `#0b0e14` | fundo da aplicação |
| `--clv-surface-1` | `#12161f` | painéis, barras |
| `--clv-surface-2` | `#1a1f2b` | cards |
| `--clv-surface-3` | `#232a38` | hover/realce de superfície |
| `--clv-border` | `#2a3242` | bordas/divisores |
| `--clv-text` | `#e6e9ef` | texto principal |
| `--clv-text-muted` | `#9aa4b2` | secundário |
| `--clv-text-subtle` | `#6b7686` | rótulos/placeholder |

### Acento (marca, ações, foco)

`--clv-accent` `#6366f1` · hover `--clv-accent-hover` `#818cf8` · pressed
`--clv-accent-press` `#4f52d6` · texto sobre acento `--clv-accent-fg` `#fff` ·
fundo sutil `--clv-accent-subtle` · anel de foco `--clv-ring`.

### Status (semântico) — significado fixo

| Estado | Token | Cor | Significado |
|--------|-------|-----|-------------|
| Trancada | `--clv-ok` | esmeralda | seguro / OK |
| Destrancada | `--clv-warn` | âmbar | atenção (aberta) |
| Alarme/erro | `--clv-danger` | vermelho-rosado | falha, arrombamento, senha errada |
| Offline | `--clv-offline` | ardósia | sem conexão / desconhecido |

> **Regra:** o acento (índigo) é da **marca e das ações**, nunca de status. Estado
> da porta usa exclusivamente a paleta de status. Cor nunca é o único indicador —
> sempre acompanhar de ícone/rótulo (acessibilidade).

## Tipografia

- **Sans (UI):** Inter (fallback `system-ui`). **Mono:** JetBrains Mono — para
  IDs de dispositivo, senhas mascaradas, timestamps, logs.
- **Escala:** `xs 12` · `sm 13` · `md 15 (corpo)` · `lg 18` · `xl 22` · `2xl 28`.
  Entrelinha 1.5. Pesos 400/500/600/700.
- Títulos em 600/700; corpo 400; rótulos/rótulos de botão 500/600.

## Espaçamento, raio e elevação

- **Espaçamento** base 4px: tokens `--clv-space-1..16` (4,8,12,16,20,24,32,40,48,64).
  Padrão interno de card = `space-5/6`; gaps de lista = `space-3`.
- **Raio:** `sm 6` (inputs/chips) · `md 10` (botões) · `lg 14` (cards) · `xl 20`
  (modais) · `full` (pílulas/avatares).
- **Elevação:** `--clv-shadow-1..3`; foco/ativo pode usar `--clv-glow-accent`
  (realce índigo). No escuro, hierarquia vem mais da superfície que da sombra.

## Movimento

Durações `fast 120 / base 180 / slow 240` ms, easing `--clv-ease`
`cubic-bezier(.2,0,0,1)`. Transições em hover/estado e mudança de status da porta.
Respeitar `prefers-reduced-motion` (tokens zeram sozinhos).

## Ícones

Line icons (recomendado **Lucide**), traço 1.5px, tamanhos 20/24px, herdando
`currentColor`. Ícones-chave: cadeado aberto/fechado, wifi/sinal, chave, usuário,
engrenagem, escudo, alerta.

## Componentes (especificação)

Estados obrigatórios em todos: **default, hover, active/pressed, focus-visible
(anel `--clv-ring`), disabled, loading**.

- **Botão** — primário (fundo `--clv-accent`, texto `--clv-accent-fg`),
  secundário (superfície + borda), fantasma (só texto/acento), perigo
  (`--clv-danger`). Raio `md`, altura 36–40px, padding `space-3/4`.
- **Input / Select / Search** — superfície `surface-2`, borda `--clv-border`,
  foco com anel; rótulo `text-subtle`; erro usa `--clv-danger`.
- **Card de tranca** — `surface-2`, raio `lg`, padding `space-5`; nome +
  **badge de status** + ação rápida (abrir/trancar) + linha de metadados (mono).
- **Badge de status** — pílula (`radius-full`) com ponto + rótulo; cores da
  paleta de status; sempre com ícone/texto (não só cor).
- **Toggle / Switch** — trilho `surface-3`, botão que desliza; ligado = `--clv-accent`.
- **Toast / Alerta** — sucesso/atenção/erro/info usando status; borda esquerda
  colorida + ícone; auto-dismiss respeitando reduced-motion.
- **Navegação** — barra lateral `surface-1`; item ativo com fundo `accent-subtle`
  e texto/acento índigo.
- **Tabela/Lista de eventos (auditoria)** — timestamps e IDs em mono; zebra sutil
  com `surface-3`.

## Acessibilidade

- Contraste mínimo **4.5:1** para texto (verificar acento sobre superfícies).
- **Foco sempre visível** (`focus-visible` com `--clv-ring`); navegável por teclado.
- **Cor nunca sozinha**: status sempre com ícone + rótulo.
- Alvos de toque ≥ 40px; `prefers-reduced-motion` respeitado.

## Como usar no front-end

Importar os tokens uma vez (ex.: em `src/main.tsx`):

```ts
import "./styles/tokens.css";
```

Consumir via `var(--clv-*)` em CSS/estilos **ou** pelas utilities do Tailwind — o
tema já está mapeado aos tokens em
[../web/frontend/tailwind.config.js](../frontend/tailwind.config.js), então
`bg-bg`, `bg-surface-2`, `text-fg-muted`, `bg-accent`, `text-ok`, `rounded-lg`,
`font-mono` etc. herdam a troca de tema sozinhos. Alternar tema definindo
`document.documentElement.dataset.theme = "light" | "dark"`.

> Como as cores apontam para `var(...)`, modificadores de opacidade (`bg-accent/50`)
> não se aplicam; use os tokens de transparência dedicados (`bg-accent-subtle`,
> `bg-ok-subtle`, …).

> Guia visual (living style guide) publicado como artifact — ver a conversa. O
> arquivo-fonte da verdade continua sendo `tokens.css` + este documento.
