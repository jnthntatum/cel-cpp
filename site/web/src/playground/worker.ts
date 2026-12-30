interface CelWasmModule {
  evaluateJson(requestJson: string): string;
  getMetadataJson(): string;
}

type CreateModuleFn = (opts: {
  locateFile?: (path: string) => string;
}) => Promise<CelWasmModule>;

type WorkerRequest =
  | { id: number; type: 'init'; baseUrl: string }
  | { id: number; type: 'metadata' }
  | { id: number; type: 'evaluate'; payload: string };

type WorkerResponse =
  | { id: number; ok: true; payload?: string }
  | { id: number; ok: false; error: string };

let modulePromise: Promise<CelWasmModule> | null = null;

async function loadWasmModule(baseUrl: string): Promise<CelWasmModule> {
  const normalizedBase = baseUrl.endsWith('/') ? baseUrl : `${baseUrl}/`;
  const wasmDir = new URL(`${normalizedBase}wasm/`, self.location.origin).href;
  const jsUrl = `${wasmDir}cel_playground.js`;

  const imported = (await import(/* @vite-ignore */ jsUrl)) as {
    default: CreateModuleFn;
  };
  const createModule = imported.default;
  if (typeof createModule !== 'function') {
    throw new Error(`Failed to load WASM factory from ${jsUrl}`);
  }
  return createModule({
    locateFile: (path: string) => `${wasmDir}${path}`,
  });
}

self.onmessage = async (event: MessageEvent<WorkerRequest>) => {
  const msg = event.data;
  try {
    if (msg.type === 'init') {
      if (!modulePromise) {
        modulePromise = loadWasmModule(msg.baseUrl);
      }
      await modulePromise;
      const reply: WorkerResponse = { id: msg.id, ok: true };
      self.postMessage(reply);
      return;
    }

    if (!modulePromise) {
      throw new Error('WASM module has not been initialized');
    }
    const mod = await modulePromise;

    if (msg.type === 'metadata') {
      const reply: WorkerResponse = {
        id: msg.id,
        ok: true,
        payload: mod.getMetadataJson(),
      };
      self.postMessage(reply);
      return;
    }

    if (msg.type === 'evaluate') {
      const resultJson = mod.evaluateJson(msg.payload);
      const reply: WorkerResponse = {
        id: msg.id,
        ok: true,
        payload: resultJson,
      };
      self.postMessage(reply);
      return;
    }
  } catch (err) {
    const message = err instanceof Error ? err.message : String(err);
    const reply: WorkerResponse = { id: msg.id, ok: false, error: message };
    self.postMessage(reply);
  }
};
