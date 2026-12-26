// Only one Preferences flush may be in flight. Every subsequent write reads
// the latest model, including edits made while the previous flush was pending.
export class SaveQueue {
  private dirty: boolean = false;
  private writing: boolean = false;
  private writeCurrent: () => Promise<void>;
  private report: (error: Error | undefined) => void;

  constructor(writeCurrent: () => Promise<void>, report: (error: Error | undefined) => void) {
    this.writeCurrent = writeCurrent;
    this.report = report;
  }

  get pending(): boolean {
    return this.dirty || this.writing;
  }

  save(): Promise<void> {
    this.dirty = true;
    return this.retry();
  }

  async retry(): Promise<void> {
    if (this.writing || !this.dirty) {
      return;
    }
    this.writing = true;
    try {
      while (this.dirty) {
        this.dirty = false;
        await this.writeCurrent();
      }
    } catch (error) {
      this.dirty = true;
      this.report(error as Error);
      return;
    } finally {
      this.writing = false;
    }
    this.report(undefined);
  }
}
