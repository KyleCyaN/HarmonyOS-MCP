/** Counts up to a limit. */
export class Counter {
  private current: number = 0;
  private readonly limit: number;

  constructor(limit: number) {
    this.limit = limit;
  }

  get value(): number {
    return this.current;
  }

  /** Returns false when the limit is reached. */
  add(): boolean {
    if (this.current >= this.limit) {
      return false;
    }
    this.current += 1;
    return true;
  }

  reset(): void {
    this.current = 0;
  }
}
