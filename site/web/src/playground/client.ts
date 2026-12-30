import type {
  EvaluateRequest,
  EvaluateResponse,
  MetadataResponse,
} from './types';

interface PendingRequest {
  resolve: (value: string | undefined) => void;
  reject: (reason: Error) => void;
  timer: ReturnType<typeof setTimeout> | null;
}

type WorkerReply =
  | { id: number; ok: true; payload?: string }
  | { id: number; ok: false; error: string };

export class CelPlaygroundClient {
  private worker: Worker | null = null;
  private nextId = 1;
  private pending = new Map<number, PendingRequest>();
  private initialized = false;
  private readonly baseUrl: string;

  constructor(baseUrl: string = import.meta.env.BASE_URL) {
    this.baseUrl = baseUrl;
  }

  private ensureWorker(): Worker {
    if (this.worker) {
      return this.worker;
    }
    const worker = new Worker(new URL('./worker.ts', import.meta.url), {
      type: 'module',
    });
    worker.onmessage = (event: MessageEvent<WorkerReply>) => {
      const reply = event.data;
      const entry = this.pending.get(reply.id);
      if (!entry) {
        return;
      }
      this.pending.delete(reply.id);
      if (entry.timer !== null) {
        clearTimeout(entry.timer);
      }
      if (reply.ok) {
        entry.resolve(reply.payload);
      } else {
        entry.reject(new Error(reply.error));
      }
    };
    worker.onerror = (event: ErrorEvent) => {
      const err = new Error(event.message || 'Web Worker error');
      this.resetWorker(err);
    };
    this.worker = worker;
    this.initialized = false;
    return worker;
  }

  private resetWorker(reason: Error): void {
    if (this.worker) {
      this.worker.terminate();
      this.worker = null;
    }
    this.initialized = false;
    for (const [, entry] of this.pending) {
      if (entry.timer !== null) {
        clearTimeout(entry.timer);
      }
      entry.reject(reason);
    }
    this.pending.clear();
  }

  private send(
    message: Record<string, unknown>,
    timeoutMs: number | null,
  ): Promise<string | undefined> {
    const worker = this.ensureWorker();
    const id = this.nextId++;
    return new Promise((resolve, reject) => {
      let timer: ReturnType<typeof setTimeout> | null = null;
      if (timeoutMs !== null) {
        timer = setTimeout(() => {
          this.resetWorker(
            new Error(`Evaluation timed out after ${timeoutMs}ms`),
          );
        }, timeoutMs);
      }
      this.pending.set(id, { resolve, reject, timer });
      worker.postMessage({ id, ...message });
    });
  }

  async init(): Promise<void> {
    if (this.initialized && this.worker) {
      return;
    }
    await this.send({ type: 'init', baseUrl: this.baseUrl }, 30000);
    this.initialized = true;
  }

  async getMetadata(): Promise<MetadataResponse> {
    await this.init();
    const raw = await this.send({ type: 'metadata' }, 5000);
    if (!raw) {
      return { extensions: [] };
    }
    return JSON.parse(raw) as MetadataResponse;
  }

  async evaluate(
    request: EvaluateRequest,
    timeoutMs = 3000,
  ): Promise<EvaluateResponse> {
    await this.init();
    const raw = await this.send(
      { type: 'evaluate', payload: JSON.stringify(request) },
      timeoutMs,
    );
    if (!raw) {
      throw new Error('Empty response from WASM engine');
    }
    return JSON.parse(raw) as EvaluateResponse;
  }

  dispose(): void {
    this.resetWorker(new Error('Playground client disposed'));
  }
}
