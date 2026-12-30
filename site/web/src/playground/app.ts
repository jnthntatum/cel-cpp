import { CelPlaygroundClient } from './client';
import { PLAYGROUND_PRESETS, type PlaygroundPreset } from './presets';
import type {
  ContainerAlias,
  EnvConfig,
  EvaluateResponse,
  ExtensionConfig,
  ExtensionMetadata,
  FunctionConfig,
  FunctionSelector,
  TypeDeclaration,
  VariableConfig,
} from './types';

function deepClone<T>(value: T): T {
  return JSON.parse(JSON.stringify(value)) as T;
}

function escapeHtml(text: string): string {
  return text
    .replace(/&/g, '&amp;')
    .replace(/</g, '&lt;')
    .replace(/>/g, '&gt;')
    .replace(/"/g, '&quot;');
}

function splitCsv(raw: string): string[] {
  return raw
    .split(',')
    .map((s) => s.trim())
    .filter((s) => s.length > 0);
}

function parseFunctionSelectors(raw: string): FunctionSelector[] {
  return raw
    .split('\n')
    .map((line) => line.trim())
    .filter((line) => line.length > 0)
    .map((line) => {
      const colonIdx = line.indexOf(':');
      if (colonIdx === -1) {
        return { name: line };
      }
      const name = line.slice(0, colonIdx).trim();
      const overloadIds = splitCsv(line.slice(colonIdx + 1));
      return overloadIds.length > 0 ? { name, overloadIds } : { name };
    })
    .filter((sel) => sel.name.length > 0);
}

function formatFunctionSelectors(selectors?: FunctionSelector[]): string {
  if (!selectors || selectors.length === 0) {
    return '';
  }
  return selectors
    .map((s) =>
      s.overloadIds && s.overloadIds.length > 0
        ? `${s.name}: ${s.overloadIds.join(', ')}`
        : s.name,
    )
    .join('\n');
}

function cleanEnvConfig(env: EnvConfig): EnvConfig {
  const out: EnvConfig = {};
  if (env.name && env.name.trim()) out.name = env.name.trim();
  if (env.description && env.description.trim()) {
    out.description = env.description.trim();
  }
  if (env.contextVariable && env.contextVariable.trim()) {
    out.contextVariable = env.contextVariable.trim();
  }
  if (env.container) {
    const c: EnvConfig['container'] = {};
    if (env.container.name && env.container.name.trim()) {
      c.name = env.container.name.trim();
    }
    if (env.container.abbreviations && env.container.abbreviations.length > 0) {
      c.abbreviations = env.container.abbreviations;
    }
    if (env.container.aliases && env.container.aliases.length > 0) {
      const valid = env.container.aliases.filter(
        (a) => a.alias.trim() && a.qualifiedName.trim(),
      );
      if (valid.length > 0) c.aliases = valid;
    }
    if (Object.keys(c).length > 0) out.container = c;
  }
  if (env.extensions && env.extensions.length > 0) {
    out.extensions = env.extensions.map((ext) =>
      ext.version && ext.version !== '0'
        ? { name: ext.name, version: ext.version }
        : { name: ext.name },
    );
  }
  if (env.stdlib) {
    const s: EnvConfig['stdlib'] = {};
    if (env.stdlib.disabled) s.disabled = true;
    if (env.stdlib.disableMacros) s.disableMacros = true;
    if (env.stdlib.includeMacros && env.stdlib.includeMacros.length > 0) {
      s.includeMacros = env.stdlib.includeMacros;
    }
    if (env.stdlib.excludeMacros && env.stdlib.excludeMacros.length > 0) {
      s.excludeMacros = env.stdlib.excludeMacros;
    }
    if (env.stdlib.includeFunctions && env.stdlib.includeFunctions.length > 0) {
      s.includeFunctions = env.stdlib.includeFunctions;
    }
    if (env.stdlib.excludeFunctions && env.stdlib.excludeFunctions.length > 0) {
      s.excludeFunctions = env.stdlib.excludeFunctions;
    }
    if (Object.keys(s).length > 0) out.stdlib = s;
  }
  if (env.types && env.types.length > 0) {
    const valid = env.types.filter((t) => t.name.trim().length > 0);
    if (valid.length > 0) out.types = valid;
  }
  if (env.variables && env.variables.length > 0) {
    const valid = env.variables.filter((v) => v.name.trim().length > 0);
    if (valid.length > 0) out.variables = valid;
  }
  if (env.functions && env.functions.length > 0) {
    const valid = env.functions.filter(
      (f) => f.name.trim().length > 0 && f.overloads.length > 0,
    );
    if (valid.length > 0) out.functions = valid;
  }
  return out;
}

export function mountPlayground(container: HTMLElement): () => void {
  const client = new CelPlaygroundClient();
  let availableExtensions: ExtensionMetadata[] = [];
  let envConfig: EnvConfig = deepClone(PLAYGROUND_PRESETS[0].env);
  let activeEnvTab: 'builder' | 'json' = 'builder';
  let activeOutputTab: 'result' | 'diagnostics' | 'ast' = 'result';
  let lastResponse: EvaluateResponse | null = null;
  let lastDurationMs: number | null = null;
  let jsonEnvError: string | null = null;
  let bindingsError: string | null = null;
  let running = false;

  container.innerHTML = `
    <div class="pg-shell">
      <header class="pg-header">
        <div class="pg-brand">
          <span class="pg-logo">CEL</span>
          <div class="pg-title-group">
            <h1>cel-cpp Playground</h1>
            <nav class="pg-nav" aria-label="Site navigation">
              <span class="pg-nav-item pg-nav-active">Playground</span>
              <!-- Future documentation pages link mounts here -->
            </nav>
          </div>
        </div>
        <div class="pg-header-controls">
          <label class="pg-preset-label">
            <span>Preset</span>
            <select id="pg-preset-select" class="pg-select"></select>
          </label>
          <span id="pg-wasm-status" class="pg-badge pg-badge-loading">Loading WASM…</span>
        </div>
      </header>

      <main class="pg-main">
        <section class="pg-column pg-left">
          <div class="pg-card">
            <div class="pg-card-header">
              <h2>Expression</h2>
              <div class="pg-toolbar">
                <label class="pg-checkbox-inline" title="Skip runtime evaluation and inspect static type & AST only">
                  <input type="checkbox" id="pg-compile-only" />
                  <span>Compile only</span>
                </label>
                <label class="pg-inline-number" title="Maximum comprehension iterations (clamped to 100,000)">
                  <span>Max iters</span>
                  <input type="number" id="pg-max-iters" value="10000" min="1" max="100000" step="1000" />
                </label>
                <button id="pg-run-btn" class="pg-btn pg-btn-primary" type="button">
                  Run <kbd>⌘↵</kbd>
                </button>
              </div>
            </div>
            <textarea
              id="pg-expression"
              class="pg-code-input pg-expr-input"
              spellcheck="false"
              placeholder="Enter a CEL expression..."
            ></textarea>
          </div>

          <div class="pg-card">
            <div class="pg-card-header">
              <h2>Runtime Inputs (JSON Bindings)</h2>
              <span class="pg-hint">Coerced using declared variable types</span>
            </div>
            <textarea
              id="pg-bindings"
              class="pg-code-input pg-bindings-input"
              spellcheck="false"
              placeholder="{}"
            ></textarea>
            <div id="pg-bindings-error" class="pg-inline-error" hidden></div>
          </div>

          <div class="pg-card pg-env-card">
            <div class="pg-card-header">
              <h2>Environment Configuration</h2>
              <div class="pg-tabs" role="tablist">
                <button type="button" class="pg-tab pg-tab-active" data-env-tab="builder">Builder</button>
                <button type="button" class="pg-tab" data-env-tab="json">JSON</button>
              </div>
            </div>
            <div id="pg-env-builder" class="pg-env-builder"></div>
            <div id="pg-env-json-wrap" class="pg-env-json-wrap" hidden>
              <textarea
                id="pg-env-json"
                class="pg-code-input pg-env-json-input"
                spellcheck="false"
              ></textarea>
              <div id="pg-env-json-error" class="pg-inline-error" hidden></div>
            </div>
          </div>
        </section>

        <section class="pg-column pg-right">
          <div class="pg-card pg-output-card">
            <div class="pg-card-header">
              <div class="pg-output-title">
                <h2>Output</h2>
                <span id="pg-eval-badge" class="pg-badge pg-badge-neutral">Idle</span>
                <span id="pg-eval-time" class="pg-meta"></span>
              </div>
              <div class="pg-tabs" role="tablist">
                <button type="button" class="pg-tab pg-tab-active" data-out-tab="result">Result</button>
                <button type="button" class="pg-tab" data-out-tab="diagnostics">Diagnostics</button>
                <button type="button" class="pg-tab" data-out-tab="ast">Checked AST</button>
              </div>
            </div>
            <div id="pg-output-body" class="pg-output-body">
              <p class="pg-placeholder">Press <strong>Run</strong> to compile and evaluate.</p>
            </div>
          </div>
        </section>
      </main>
    </div>
  `;

  const presetSelect = container.querySelector<HTMLSelectElement>('#pg-preset-select')!;
  const wasmStatus = container.querySelector<HTMLSpanElement>('#pg-wasm-status')!;
  const exprInput = container.querySelector<HTMLTextAreaElement>('#pg-expression')!;
  const compileOnlyInput = container.querySelector<HTMLInputElement>('#pg-compile-only')!;
  const maxItersInput = container.querySelector<HTMLInputElement>('#pg-max-iters')!;
  const runBtn = container.querySelector<HTMLButtonElement>('#pg-run-btn')!;
  const bindingsInput = container.querySelector<HTMLTextAreaElement>('#pg-bindings')!;
  const bindingsErrorEl = container.querySelector<HTMLDivElement>('#pg-bindings-error')!;
  const envBuilderEl = container.querySelector<HTMLDivElement>('#pg-env-builder')!;
  const envJsonWrapEl = container.querySelector<HTMLDivElement>('#pg-env-json-wrap')!;
  const envJsonInput = container.querySelector<HTMLTextAreaElement>('#pg-env-json')!;
  const envJsonErrorEl = container.querySelector<HTMLDivElement>('#pg-env-json-error')!;
  const evalBadge = container.querySelector<HTMLSpanElement>('#pg-eval-badge')!;
  const evalTime = container.querySelector<HTMLSpanElement>('#pg-eval-time')!;
  const outputBody = container.querySelector<HTMLDivElement>('#pg-output-body')!;

  // Populate presets dropdown.
  for (const preset of PLAYGROUND_PRESETS) {
    const opt = document.createElement('option');
    opt.value = preset.id;
    opt.textContent = preset.label;
    presetSelect.appendChild(opt);
  }

  function syncJsonEditorFromState(): void {
    envJsonInput.value = JSON.stringify(cleanEnvConfig(envConfig), null, 2);
    jsonEnvError = null;
    envJsonErrorEl.hidden = true;
    envJsonErrorEl.textContent = '';
  }

  function findEnabledExtension(meta: ExtensionMetadata): ExtensionConfig | undefined {
    return (envConfig.extensions ?? []).find(
      (e) => e.name === meta.alias || e.name === meta.name,
    );
  }

  function renderEnvBuilder(): void {
    const extensionsHtml = availableExtensions.length
      ? availableExtensions
          .map((meta) => {
            const active = findEnabledExtension(meta);
            const checked = active ? 'checked' : '';
            const currentVer = active?.version ?? '0';
            const versionOptions: string[] = [];
            for (let v = 0; v <= meta.latestVersion; v++) {
              const sel = currentVer === String(v) ? 'selected' : '';
              versionOptions.push(`<option value="${v}" ${sel}>v${v}</option>`);
            }
            const latestSel = currentVer === 'latest' ? 'selected' : '';
            versionOptions.push(`<option value="latest" ${latestSel}>latest</option>`);
            return `
              <div class="pg-ext-item" title="${escapeHtml(meta.description)}">
                <label class="pg-ext-check">
                  <input type="checkbox" data-ext-toggle="${escapeHtml(meta.alias)}" ${checked} />
                  <span class="pg-ext-name">${escapeHtml(meta.alias)}</span>
                </label>
                <select class="pg-select pg-select-xs" data-ext-ver="${escapeHtml(meta.alias)}" ${active ? '' : 'disabled'}>
                  ${versionOptions.join('')}
                </select>
              </div>
            `;
          })
          .join('')
      : `<p class="pg-muted">Waiting for WASM extension metadata…</p>`;

    const variables = envConfig.variables ?? [];
    const variablesRows = variables
      .map((v, idx) => {
        const constStr =
          v.constantValue !== undefined ? JSON.stringify(v.constantValue) : '';
        return `
          <div class="pg-row-grid pg-var-row">
            <input type="text" class="pg-input" placeholder="name" data-var-field="name" data-idx="${idx}" value="${escapeHtml(v.name)}" />
            <input type="text" class="pg-input" placeholder="type (e.g. int, list<string>)" data-var-field="type" data-idx="${idx}" value="${escapeHtml(v.type ?? '')}" />
            <input type="text" class="pg-input" placeholder="const JSON (optional)" data-var-field="const" data-idx="${idx}" value="${escapeHtml(constStr)}" />
            <button type="button" class="pg-btn pg-btn-icon" data-remove-var="${idx}" title="Remove variable">×</button>
          </div>
        `;
      })
      .join('');

    const containerCfg = envConfig.container ?? {};
    const aliases = containerCfg.aliases ?? [];
    const aliasRows = aliases
      .map(
        (a, idx) => `
        <div class="pg-row-grid pg-alias-row">
          <input type="text" class="pg-input" placeholder="alias" data-alias-field="alias" data-idx="${idx}" value="${escapeHtml(a.alias)}" />
          <input type="text" class="pg-input" placeholder="qualified.Name" data-alias-field="qualifiedName" data-idx="${idx}" value="${escapeHtml(a.qualifiedName)}" />
          <button type="button" class="pg-btn pg-btn-icon" data-remove-alias="${idx}" title="Remove alias">×</button>
        </div>
      `,
      )
      .join('');

    const stdlib = envConfig.stdlib ?? {};
    const types = envConfig.types ?? [];
    const typeRows = types
      .map(
        (t, idx) => `
        <div class="pg-row-grid pg-alias-row">
          <input type="text" class="pg-input" placeholder="com.example.MyType" data-type-field="name" data-idx="${idx}" value="${escapeHtml(t.name)}" />
          <input type="text" class="pg-input" placeholder="params (e.g. ~K, ~V)" data-type-field="params" data-idx="${idx}" value="${escapeHtml((t.params ?? []).join(', '))}" />
          <button type="button" class="pg-btn pg-btn-icon" data-remove-type="${idx}" title="Remove type">×</button>
        </div>
      `,
      )
      .join('');

    const functions = envConfig.functions ?? [];
    const fnRows = functions
      .map((f, idx) => {
        const firstOverload = f.overloads[0] ?? { signature: '', returnType: '' };
        return `
          <div class="pg-row-grid pg-var-row">
            <input type="text" class="pg-input" placeholder="func name" data-fn-field="name" data-idx="${idx}" value="${escapeHtml(f.name)}" />
            <input type="text" class="pg-input" placeholder="signature (e.g. string.foo(int))" data-fn-field="signature" data-idx="${idx}" value="${escapeHtml(firstOverload.signature ?? '')}" />
            <input type="text" class="pg-input" placeholder="return type" data-fn-field="returnType" data-idx="${idx}" value="${escapeHtml(firstOverload.returnType ?? '')}" />
            <button type="button" class="pg-btn pg-btn-icon" data-remove-fn="${idx}" title="Remove function">×</button>
          </div>
        `;
      })
      .join('');

    envBuilderEl.innerHTML = `
      <details class="pg-section" open>
        <summary>Standard Extensions</summary>
        <div class="pg-ext-grid">${extensionsHtml}</div>
      </details>

      <details class="pg-section" open>
        <summary>Variables (${variables.length})</summary>
        <div class="pg-section-body">
          ${variablesRows || '<p class="pg-muted">No variables declared.</p>'}
          <button type="button" class="pg-btn pg-btn-sm" id="pg-add-var">+ Add variable</button>
        </div>
      </details>

      <details class="pg-section">
        <summary>Container &amp; Namespace</summary>
        <div class="pg-section-body">
          <div class="pg-field-grid">
            <label class="pg-field">
              <span>Container Name</span>
              <input type="text" class="pg-input" id="pg-container-name" placeholder="e.g. google.protobuf" value="${escapeHtml(containerCfg.name ?? '')}" />
            </label>
            <label class="pg-field">
              <span>Abbreviations (comma-separated)</span>
              <input type="text" class="pg-input" id="pg-container-abbr" placeholder="e.g. google.protobuf.Timestamp" value="${escapeHtml((containerCfg.abbreviations ?? []).join(', '))}" />
            </label>
          </div>
          <div class="pg-subsection-label">Aliases</div>
          ${aliasRows}
          <button type="button" class="pg-btn pg-btn-sm" id="pg-add-alias">+ Add alias</button>
        </div>
      </details>

      <details class="pg-section">
        <summary>Standard Library (stdlib)</summary>
        <div class="pg-section-body">
          <div class="pg-checkbox-row">
            <label class="pg-checkbox-inline">
              <input type="checkbox" id="pg-stdlib-disabled" ${stdlib.disabled ? 'checked' : ''} />
              <span>Disable entire stdlib</span>
            </label>
            <label class="pg-checkbox-inline">
              <input type="checkbox" id="pg-stdlib-disable-macros" ${stdlib.disableMacros ? 'checked' : ''} />
              <span>Disable all stdlib macros</span>
            </label>
          </div>
          <div class="pg-field-grid">
            <label class="pg-field">
              <span>Include Macros (comma-separated)</span>
              <input type="text" class="pg-input" id="pg-stdlib-inc-macros" placeholder="e.g. all, exists, map" value="${escapeHtml((stdlib.includeMacros ?? []).join(', '))}" />
            </label>
            <label class="pg-field">
              <span>Exclude Macros (comma-separated)</span>
              <input type="text" class="pg-input" id="pg-stdlib-exc-macros" placeholder="e.g. has, exists_one" value="${escapeHtml((stdlib.excludeMacros ?? []).join(', '))}" />
            </label>
            <label class="pg-field">
              <span>Include Functions (one per line: <code>name</code> or <code>name: id1, id2</code>)</span>
              <textarea class="pg-code-input pg-mini-textarea" id="pg-stdlib-inc-fns" spellcheck="false">${escapeHtml(formatFunctionSelectors(stdlib.includeFunctions))}</textarea>
            </label>
            <label class="pg-field">
              <span>Exclude Functions (one per line: <code>name</code> or <code>name: id1, id2</code>)</span>
              <textarea class="pg-code-input pg-mini-textarea" id="pg-stdlib-exc-fns" spellcheck="false">${escapeHtml(formatFunctionSelectors(stdlib.excludeFunctions))}</textarea>
            </label>
          </div>
        </div>
      </details>

      <details class="pg-section">
        <summary>Declared Types (${types.length}) &amp; Functions (${functions.length})</summary>
        <div class="pg-section-body">
          <div class="pg-subsection-label">Opaque Types</div>
          ${typeRows || '<p class="pg-muted">No custom types declared.</p>'}
          <button type="button" class="pg-btn pg-btn-sm" id="pg-add-type">+ Add opaque type</button>

          <div class="pg-subsection-label pg-mt">Custom Function Declarations (for type-checking)</div>
          ${fnRows || '<p class="pg-muted">No custom functions declared. Use JSON tab for multi-overload functions.</p>'}
          <button type="button" class="pg-btn pg-btn-sm" id="pg-add-fn">+ Add function</button>
        </div>
      </details>
    `;

    wireEnvBuilderEvents();
  }

  function wireEnvBuilderEvents(): void {
    // Extension checkboxes & versions
    envBuilderEl
      .querySelectorAll<HTMLInputElement>('[data-ext-toggle]')
      .forEach((checkbox) => {
        checkbox.addEventListener('change', () => {
          const alias = checkbox.dataset.extToggle!;
          const meta = availableExtensions.find((e) => e.alias === alias);
          if (!meta) return;
          const verSelect = envBuilderEl.querySelector<HTMLSelectElement>(
            `[data-ext-ver="${alias}"]`,
          );
          const list = (envConfig.extensions ?? []).filter(
            (e) => e.name !== meta.alias && e.name !== meta.name,
          );
          if (checkbox.checked) {
            list.push({ name: meta.alias, version: verSelect?.value || 'latest' });
            if (verSelect) verSelect.disabled = false;
          } else {
            if (verSelect) verSelect.disabled = true;
          }
          envConfig.extensions = list;
          syncJsonEditorFromState();
        });
      });

    envBuilderEl
      .querySelectorAll<HTMLSelectElement>('[data-ext-ver]')
      .forEach((select) => {
        select.addEventListener('change', () => {
          const alias = select.dataset.extVer!;
          const meta = availableExtensions.find((e) => e.alias === alias);
          if (!meta) return;
          const target = findEnabledExtension(meta);
          if (target) {
            target.version = select.value;
            syncJsonEditorFromState();
          }
        });
      });

    // Variables
    envBuilderEl.querySelector('#pg-add-var')?.addEventListener('click', () => {
      envConfig.variables = [...(envConfig.variables ?? []), { name: '', type: 'string' }];
      renderEnvBuilder();
      syncJsonEditorFromState();
    });
    envBuilderEl
      .querySelectorAll<HTMLButtonElement>('[data-remove-var]')
      .forEach((btn) => {
        btn.addEventListener('click', () => {
          const idx = Number(btn.dataset.removeVar);
          envConfig.variables = (envConfig.variables ?? []).filter((_, i) => i !== idx);
          renderEnvBuilder();
          syncJsonEditorFromState();
        });
      });
    envBuilderEl
      .querySelectorAll<HTMLInputElement>('[data-var-field]')
      .forEach((input) => {
        input.addEventListener('input', () => {
          const idx = Number(input.dataset.idx);
          const field = input.dataset.varField!;
          const vars: VariableConfig[] = envConfig.variables ?? [];
          const item = vars[idx];
          if (!item) return;
          if (field === 'name') item.name = input.value;
          else if (field === 'type') {
            item.type = input.value;
            delete item.typeInfo;
          } else if (field === 'const') {
            const trimmed = input.value.trim();
            if (!trimmed) {
              delete item.constantValue;
            } else {
              try {
                item.constantValue = JSON.parse(trimmed);
                input.classList.remove('pg-input-invalid');
              } catch {
                input.classList.add('pg-input-invalid');
                return;
              }
            }
          }
          syncJsonEditorFromState();
        });
      });

    // Container
    const containerNameEl = envBuilderEl.querySelector<HTMLInputElement>('#pg-container-name');
    const containerAbbrEl = envBuilderEl.querySelector<HTMLInputElement>('#pg-container-abbr');
    containerNameEl?.addEventListener('input', () => {
      envConfig.container = { ...(envConfig.container ?? {}), name: containerNameEl.value };
      syncJsonEditorFromState();
    });
    containerAbbrEl?.addEventListener('input', () => {
      envConfig.container = {
        ...(envConfig.container ?? {}),
        abbreviations: splitCsv(containerAbbrEl.value),
      };
      syncJsonEditorFromState();
    });
    envBuilderEl.querySelector('#pg-add-alias')?.addEventListener('click', () => {
      const prev = envConfig.container?.aliases ?? [];
      envConfig.container = {
        ...(envConfig.container ?? {}),
        aliases: [...prev, { alias: '', qualifiedName: '' }],
      };
      renderEnvBuilder();
      syncJsonEditorFromState();
    });
    envBuilderEl
      .querySelectorAll<HTMLButtonElement>('[data-remove-alias]')
      .forEach((btn) => {
        btn.addEventListener('click', () => {
          const idx = Number(btn.dataset.removeAlias);
          const prev = envConfig.container?.aliases ?? [];
          envConfig.container = {
            ...(envConfig.container ?? {}),
            aliases: prev.filter((_, i) => i !== idx),
          };
          renderEnvBuilder();
          syncJsonEditorFromState();
        });
      });
    envBuilderEl
      .querySelectorAll<HTMLInputElement>('[data-alias-field]')
      .forEach((input) => {
        input.addEventListener('input', () => {
          const idx = Number(input.dataset.idx);
          const field = input.dataset.aliasField as keyof ContainerAlias;
          const list = envConfig.container?.aliases ?? [];
          if (list[idx]) {
            list[idx][field] = input.value;
            syncJsonEditorFromState();
          }
        });
      });

    // Stdlib
    const stdDisabled = envBuilderEl.querySelector<HTMLInputElement>('#pg-stdlib-disabled');
    const stdNoMacros = envBuilderEl.querySelector<HTMLInputElement>('#pg-stdlib-disable-macros');
    const stdIncMacros = envBuilderEl.querySelector<HTMLInputElement>('#pg-stdlib-inc-macros');
    const stdExcMacros = envBuilderEl.querySelector<HTMLInputElement>('#pg-stdlib-exc-macros');
    const stdIncFns = envBuilderEl.querySelector<HTMLTextAreaElement>('#pg-stdlib-inc-fns');
    const stdExcFns = envBuilderEl.querySelector<HTMLTextAreaElement>('#pg-stdlib-exc-fns');

    const updateStdlib = () => {
      envConfig.stdlib = {
        disabled: stdDisabled?.checked || false,
        disableMacros: stdNoMacros?.checked || false,
        includeMacros: splitCsv(stdIncMacros?.value ?? ''),
        excludeMacros: splitCsv(stdExcMacros?.value ?? ''),
        includeFunctions: parseFunctionSelectors(stdIncFns?.value ?? ''),
        excludeFunctions: parseFunctionSelectors(stdExcFns?.value ?? ''),
      };
      syncJsonEditorFromState();
    };
    stdDisabled?.addEventListener('change', updateStdlib);
    stdNoMacros?.addEventListener('change', updateStdlib);
    stdIncMacros?.addEventListener('input', updateStdlib);
    stdExcMacros?.addEventListener('input', updateStdlib);
    stdIncFns?.addEventListener('input', updateStdlib);
    stdExcFns?.addEventListener('input', updateStdlib);

    // Declared types
    envBuilderEl.querySelector('#pg-add-type')?.addEventListener('click', () => {
      envConfig.types = [...(envConfig.types ?? []), { name: '', kind: 'opaque', params: [] }];
      renderEnvBuilder();
      syncJsonEditorFromState();
    });
    envBuilderEl
      .querySelectorAll<HTMLButtonElement>('[data-remove-type]')
      .forEach((btn) => {
        btn.addEventListener('click', () => {
          const idx = Number(btn.dataset.removeType);
          envConfig.types = (envConfig.types ?? []).filter((_, i) => i !== idx);
          renderEnvBuilder();
          syncJsonEditorFromState();
        });
      });
    envBuilderEl
      .querySelectorAll<HTMLInputElement>('[data-type-field]')
      .forEach((input) => {
        input.addEventListener('input', () => {
          const idx = Number(input.dataset.idx);
          const field = input.dataset.typeField!;
          const list: TypeDeclaration[] = envConfig.types ?? [];
          if (!list[idx]) return;
          if (field === 'name') list[idx].name = input.value;
          else if (field === 'params') list[idx].params = splitCsv(input.value);
          syncJsonEditorFromState();
        });
      });

    // Declared functions
    envBuilderEl.querySelector('#pg-add-fn')?.addEventListener('click', () => {
      envConfig.functions = [
        ...(envConfig.functions ?? []),
        { name: '', overloads: [{ signature: '', returnType: 'string' }] },
      ];
      renderEnvBuilder();
      syncJsonEditorFromState();
    });
    envBuilderEl
      .querySelectorAll<HTMLButtonElement>('[data-remove-fn]')
      .forEach((btn) => {
        btn.addEventListener('click', () => {
          const idx = Number(btn.dataset.removeFn);
          envConfig.functions = (envConfig.functions ?? []).filter((_, i) => i !== idx);
          renderEnvBuilder();
          syncJsonEditorFromState();
        });
      });
    envBuilderEl
      .querySelectorAll<HTMLInputElement>('[data-fn-field]')
      .forEach((input) => {
        input.addEventListener('input', () => {
          const idx = Number(input.dataset.idx);
          const field = input.dataset.fnField!;
          const list: FunctionConfig[] = envConfig.functions ?? [];
          const fn = list[idx];
          if (!fn) return;
          if (!fn.overloads[0]) fn.overloads[0] = { signature: '', returnType: '' };
          if (field === 'name') fn.name = input.value;
          else if (field === 'signature') fn.overloads[0].signature = input.value;
          else if (field === 'returnType') fn.overloads[0].returnType = input.value;
          syncJsonEditorFromState();
        });
      });
  }

  function renderOutput(): void {
    if (!lastResponse) {
      outputBody.innerHTML =
        '<p class="pg-placeholder">Press <strong>Run</strong> to compile and evaluate.</p>';
      evalBadge.className = 'pg-badge pg-badge-neutral';
      evalBadge.textContent = 'Idle';
      evalTime.textContent = '';
      return;
    }

    const resp = lastResponse;
    evalTime.textContent =
      lastDurationMs !== null ? `${lastDurationMs.toFixed(1)} ms` : '';

    if (resp.ok) {
      evalBadge.className = 'pg-badge pg-badge-ok';
      evalBadge.textContent = resp.resultType ? 'OK' : 'Compiled';
    } else {
      evalBadge.className = 'pg-badge pg-badge-error';
      const labelMap: Record<string, string> = {
        request: 'Request Error',
        config: 'Config Error',
        compile: 'Compile Error',
        bind: 'Binding Error',
        eval: 'Runtime Error',
      };
      evalBadge.textContent = labelMap[resp.stage] ?? 'Error';
    }

    if (activeOutputTab === 'result') {
      if (!resp.ok) {
        outputBody.innerHTML = `
          <div class="pg-error-box">
            <div class="pg-error-stage">Failed during <strong>${escapeHtml(resp.stage)}</strong></div>
            <pre class="pg-pre">${escapeHtml(resp.error || 'Unknown error')}</pre>
          </div>
        `;
        return;
      }

      const typeMeta = `
        <div class="pg-pills">
          ${resp.checkedType ? `<span class="pg-pill">Checked type: <code>${escapeHtml(resp.checkedType)}</code></span>` : ''}
          ${resp.resultType ? `<span class="pg-pill">Runtime type: <code>${escapeHtml(resp.resultType)}</code></span>` : ''}
        </div>
      `;

      if (!resp.resultType && !resp.resultDebug) {
        outputBody.innerHTML = `
          ${typeMeta}
          <p class="pg-muted">Compile-only mode succeeded. Uncheck <strong>Compile only</strong> to evaluate.</p>
        `;
        return;
      }

      const jsonBlock =
        resp.resultJson !== undefined
          ? `
            <div class="pg-result-section">
              <h3>JSON Value</h3>
              <pre class="pg-pre">${escapeHtml(JSON.stringify(resp.resultJson, null, 2))}</pre>
            </div>
          `
          : '';

      outputBody.innerHTML = `
        ${typeMeta}
        <div class="pg-result-section">
          <h3>CEL Value (DebugString)</h3>
          <pre class="pg-pre">${escapeHtml(resp.resultDebug)}</pre>
        </div>
        ${jsonBlock}
      `;
      return;
    }

    if (activeOutputTab === 'diagnostics') {
      const issues = resp.issues ?? [];
      if (issues.length === 0 && resp.ok) {
        outputBody.innerHTML =
          '<p class="pg-muted">No compiler or runtime diagnostics.</p>';
        return;
      }
      const issuesList = issues
        .map(
          (issue) => `
          <li class="pg-issue pg-issue-${escapeHtml(issue.severity.toLowerCase())}">
            <span class="pg-issue-loc">${issue.line}:${issue.column}</span>
            <span class="pg-issue-sev">${escapeHtml(issue.severity)}</span>
            <span class="pg-issue-msg">${escapeHtml(issue.message)}</span>
          </li>
        `,
        )
        .join('');
      outputBody.innerHTML = `
        ${issues.length ? `<ul class="pg-issue-list">${issuesList}</ul>` : ''}
        ${resp.error ? `<pre class="pg-pre pg-pre-error">${escapeHtml(resp.error)}</pre>` : ''}
      `;
      return;
    }

    // AST tab
    outputBody.innerHTML = resp.astText
      ? `<pre class="pg-pre">${escapeHtml(resp.astText)}</pre>`
      : '<p class="pg-muted">No checked AST available (fix compilation errors first).</p>';
  }

  function applyPreset(preset: PlaygroundPreset): void {
    exprInput.value = preset.expression;
    compileOnlyInput.checked = Boolean(preset.compileOnly);
    bindingsInput.value = JSON.stringify(preset.bindings, null, 2);
    bindingsError = null;
    bindingsErrorEl.hidden = true;
    envConfig = deepClone(preset.env);
    renderEnvBuilder();
    syncJsonEditorFromState();
  }

  async function runEvaluation(): Promise<void> {
    if (running) return;

    // Validate JSON env if on JSON tab
    if (activeEnvTab === 'json' && jsonEnvError) {
      lastResponse = {
        ok: false,
        stage: 'config',
        error: `Invalid Environment JSON: ${jsonEnvError}`,
        issues: [],
        checkedType: '',
        astText: '',
        resultType: '',
        resultDebug: '',
      };
      lastDurationMs = null;
      renderOutput();
      return;
    }

    // Parse runtime bindings JSON
    let bindings: Record<string, unknown> = {};
    const rawBindings = bindingsInput.value.trim();
    if (rawBindings) {
      try {
        const parsed = JSON.parse(rawBindings);
        if (parsed === null || typeof parsed !== 'object' || Array.isArray(parsed)) {
          throw new Error('Runtime inputs must be a JSON object');
        }
        bindings = parsed as Record<string, unknown>;
        bindingsError = null;
        bindingsErrorEl.hidden = true;
      } catch (err) {
        bindingsError = err instanceof Error ? err.message : String(err);
        bindingsErrorEl.textContent = bindingsError;
        bindingsErrorEl.hidden = false;
        return;
      }
    }

    running = true;
    runBtn.disabled = true;
    wasmStatus.className = 'pg-badge pg-badge-loading';
    wasmStatus.textContent = 'Running…';

    const maxIters = Number.parseInt(maxItersInput.value, 10);
    const start = performance.now();
    try {
      const response = await client.evaluate({
        expression: exprInput.value,
        env: cleanEnvConfig(envConfig),
        bindings,
        compileOnly: compileOnlyInput.checked,
        maxComprehensionIterations:
          Number.isFinite(maxIters) && maxIters > 0 ? maxIters : 10000,
      });
      lastDurationMs = performance.now() - start;
      lastResponse = response;
      wasmStatus.className = 'pg-badge pg-badge-ok';
      wasmStatus.textContent = 'WASM Ready';
    } catch (err) {
      lastDurationMs = performance.now() - start;
      const msg = err instanceof Error ? err.message : String(err);
      lastResponse = {
        ok: false,
        stage: 'eval',
        error: msg,
        issues: [],
        checkedType: '',
        astText: '',
        resultType: '',
        resultDebug: '',
      };
      wasmStatus.className = 'pg-badge pg-badge-error';
      wasmStatus.textContent = 'Worker Reset';
    } finally {
      running = false;
      runBtn.disabled = false;
      renderOutput();
    }
  }

  // Env tab switching
  container
    .querySelectorAll<HTMLButtonElement>('[data-env-tab]')
    .forEach((btn) => {
      btn.addEventListener('click', () => {
        const next = btn.dataset.envTab as 'builder' | 'json';
        if (next === activeEnvTab) return;
        activeEnvTab = next;
        container
          .querySelectorAll<HTMLButtonElement>('[data-env-tab]')
          .forEach((b) => b.classList.toggle('pg-tab-active', b === btn));
        envBuilderEl.hidden = next !== 'builder';
        envJsonWrapEl.hidden = next !== 'json';
        if (next === 'json') {
          syncJsonEditorFromState();
        } else {
          renderEnvBuilder();
        }
      });
    });

  // Output tab switching
  container
    .querySelectorAll<HTMLButtonElement>('[data-out-tab]')
    .forEach((btn) => {
      btn.addEventListener('click', () => {
        activeOutputTab = btn.dataset.outTab as 'result' | 'diagnostics' | 'ast';
        container
          .querySelectorAll<HTMLButtonElement>('[data-out-tab]')
          .forEach((b) => b.classList.toggle('pg-tab-active', b === btn));
        renderOutput();
      });
    });

  // Raw JSON env editor live parsing
  envJsonInput.addEventListener('input', () => {
    const raw = envJsonInput.value.trim();
    if (!raw) {
      envConfig = {};
      jsonEnvError = null;
      envJsonErrorEl.hidden = true;
      return;
    }
    try {
      const parsed = JSON.parse(raw);
      if (parsed === null || typeof parsed !== 'object' || Array.isArray(parsed)) {
        throw new Error('Environment config must be a JSON object');
      }
      envConfig = parsed as EnvConfig;
      jsonEnvError = null;
      envJsonErrorEl.hidden = true;
    } catch (err) {
      jsonEnvError = err instanceof Error ? err.message : String(err);
      envJsonErrorEl.textContent = jsonEnvError;
      envJsonErrorEl.hidden = false;
    }
  });

  // Preset selection
  presetSelect.addEventListener('change', () => {
    const found = PLAYGROUND_PRESETS.find((p) => p.id === presetSelect.value);
    if (found) {
      applyPreset(found);
      void runEvaluation();
    }
  });

  // Run triggers
  runBtn.addEventListener('click', () => {
    void runEvaluation();
  });

  const handleShortcut = (event: KeyboardEvent) => {
    if ((event.metaKey || event.ctrlKey) && event.key === 'Enter') {
      event.preventDefault();
      void runEvaluation();
    }
  };
  exprInput.addEventListener('keydown', handleShortcut);
  bindingsInput.addEventListener('keydown', handleShortcut);
  envJsonInput.addEventListener('keydown', handleShortcut);

  // Initialize first preset and load WASM engine.
  applyPreset(PLAYGROUND_PRESETS[0]);
  void (async () => {
    try {
      const metadata = await client.getMetadata();
      availableExtensions = metadata.extensions ?? [];
      renderEnvBuilder();
      wasmStatus.className = 'pg-badge pg-badge-ok';
      wasmStatus.textContent = 'WASM Ready';
      await runEvaluation();
    } catch (err) {
      const msg = err instanceof Error ? err.message : String(err);
      wasmStatus.className = 'pg-badge pg-badge-error';
      wasmStatus.textContent = 'WASM Load Failed';
      lastResponse = {
        ok: false,
        stage: 'request',
        error: `Failed to initialize cel-cpp WASM module:\n${msg}\n\nMake sure you ran \`npm run build:wasm\` in site/web/.`,
        issues: [],
        checkedType: '',
        astText: '',
        resultType: '',
        resultDebug: '',
      };
      renderOutput();
    }
  })();

  return () => {
    client.dispose();
  };
}
