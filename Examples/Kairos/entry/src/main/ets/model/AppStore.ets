import { common, ConfigurationConstant } from '@kit.AbilityKit';
import { preferences } from '@kit.ArkData';
import { hilog } from '@kit.PerformanceAnalysisKit';
import { BusinessError, systemDateTime } from '@kit.BasicServicesKit';
import {
  AppData, DATA_VERSION, decodeAppData, FocusRecord, Priority, PRIORITY_NAMES, STATUS_NAMES, TAG_NAMES,
  TaskItem, TaskStatus, ThemeMode, TimerState, uniqueItemId
} from './Models';
import { FocusCountdown, moveTask as moveTaskInList } from './TaskLogic';
import { createSamples } from './SampleData';
import { SaveQueue } from './SaveQueue';

const STORE_NAME = 'kairos';
const DATA_KEY = 'data';
const DEFAULT_GOAL = 90;
const DEFAULT_MINUTES = 25;

@ObservedV2
export class AppStore {
  private static current: AppStore | undefined = undefined;

  // Created on first use: a static initializer runs before @Trace is applied, and the pages would not be updated.
  static get instance(): AppStore {
    if (AppStore.current === undefined) {
      AppStore.current = new AppStore();
    }
    return AppStore.current;
  }

  @Trace loadFailed: boolean = false;
  @Trace saveFailed: boolean = false;
  @Trace tasks: TaskItem[] = [];
  @Trace records: FocusRecord[] = [];
  @Trace dailyGoal: number = DEFAULT_GOAL;
  @Trace themeMode: ThemeMode = ThemeMode.System;
  @Trace timerState: TimerState = TimerState.Idle;
  @Trace totalSeconds: number = DEFAULT_MINUTES * 60;
  @Trace remainingSeconds: number = DEFAULT_MINUTES * 60;
  @Trace linkedTaskId: string = '';
  @Trace finishedCount: number = 0;
  draggingId: string = '';

  private context: common.UIAbilityContext | undefined = undefined;
  private store: preferences.Preferences | undefined = undefined;
  private timerId: number = -1;
  private countdown: FocusCountdown = new FocusCountdown();
  private nextId: number = 0;
  private saves: SaveQueue = new SaveQueue(() => this.writeCurrent(), (error: Error | undefined) => {
    this.saveFailed = error !== undefined;
    if (error) {
      hilog.error(0x0000, 'AppStore', 'Failed to save data: %{public}s', error.message);
    }
  });

  load(context: common.UIAbilityContext): void {
    this.context = context;
    // Window recreation must not replace unflushed edits with the last saved version.
    if (this.saves.pending) {
      this.applyTheme();
      return;
    }
    // Do not enable writes until the stored payload has been validated, even on a second load.
    this.store = undefined;
    this.loadFailed = true;
    try {
      const options: preferences.Options = { name: STORE_NAME };
      const store = preferences.getPreferencesSync(context, options);
      const firstRun = !store.hasSync(DATA_KEY);
      if (firstRun) {
        if (!this.prepareSamples()) {
          return;
        }
      } else {
        const text = store.getSync(DATA_KEY, '');
        const data = typeof text === 'string' ? decodeAppData(text) : undefined;
        if (!data) {
          hilog.error(0x0000, 'AppStore', 'Unsupported or invalid saved data. Writes disabled.');
          return;
        }
        this.tasks = data.tasks;
        this.records = data.records;
        this.dailyGoal = data.dailyGoal;
        this.themeMode = data.themeMode;
      }
      this.store = store;
      this.loadFailed = false;
      if (firstRun) {
        this.save();
      }
      this.applyTheme();
    } catch (error) {
      const err = error as BusinessError;
      hilog.error(0x0000, 'AppStore', 'Failed to load data: %{public}s', err.message);
    }
  }

  retryLoad(): void {
    if (this.loadFailed && this.context) {
      this.load(this.context);
    }
  }

  tr(resource: Resource, ...args: Array<string | number>): string {
    if (!this.context) {
      return '';
    }
    try {
      return this.context.resourceManager.getStringSync(resource.id, ...args);
    } catch (error) {
      hilog.error(0x0000, 'AppStore', 'Unable to read resource %{public}d: %{public}d',
        resource.id, (error as BusinessError).code);
      return '';
    }
  }

  private textByName(key: string): string {
    try {
      return this.context ? this.context.resourceManager.getStringByNameSync(key) : '';
    } catch (error) {
      hilog.error(0x0000, 'AppStore', 'Unable to read resource %{public}s: %{public}d',
        key, (error as BusinessError).code);
      return '';
    }
  }

  statusName(index: number): string {
    return STATUS_NAMES[index] ? this.textByName('core_status_' + STATUS_NAMES[index]) : '';
  }

  priorityName(index: number): string {
    return PRIORITY_NAMES[index] ? this.textByName('core_priority_' + PRIORITY_NAMES[index]) : '';
  }

  tagName(tag: string): string {
    const labels: Resource[] = [
      $r('app.string.core_tag_work'), $r('app.string.core_tag_study'),
      $r('app.string.core_tag_life'), $r('app.string.core_tag_health')
    ];
    const index = TAG_NAMES.indexOf(tag);
    return index < 0 ? tag : this.tr(labels[index]);
  }

  recordTitle(record: FocusRecord): string {
    if (record.taskId !== '') {
      return record.taskTitle;
    }
    return this.tr(record.id.startsWith('sample-record-') ?
      $r('app.string.core_sample_focus') : $r('app.string.core_focus_free'));
  }

  private save(): void {
    if (this.store) {
      this.saves.save();
    }
  }

  retrySave(): void {
    if (this.saveFailed) {
      this.saves.retry();
    }
  }

  private writeCurrent(): Promise<void> {
    if (!this.store) {
      return Promise.reject(new Error('Preferences unavailable'));
    }
    const data: AppData = {
      version: DATA_VERSION,
      tasks: this.tasks,
      records: this.records,
      dailyGoal: this.dailyGoal,
      themeMode: this.themeMode
    };
    try {
      this.store.putSync(DATA_KEY, JSON.stringify(data));
      return this.store.flush();
    } catch (error) {
      // The Preferences API can throw synchronously before it returns a Promise.
      return Promise.reject(error as Error);
    }
  }

  private createId(prefix: string): string {
    this.nextId += 1;
    const base = `${prefix}-${Date.now()}-${this.nextId}`;
    return uniqueItemId(base, this.tasks, this.records);
  }

  addTask(title: string, note: string, tag: string, priority: Priority): void {
    const name = title.trim();
    if (name.length === 0) {
      return;
    }
    const task: TaskItem = {
      id: this.createId('task'),
      title: name,
      note: note.trim(),
      tag: tag,
      priority: priority,
      status: TaskStatus.Todo,
      createdAt: Date.now(),
      completedAt: 0,
      focusMinutes: 0
    };
    this.tasks = [task, ...this.tasks];
    this.save();
  }

  updateTask(id: string, title: string, note: string, tag: string, priority: Priority): void {
    const name = title.trim();
    if (name.length === 0) {
      return;
    }
    this.tasks = this.tasks.map((task: TaskItem) => {
      if (task.id !== id) {
        return task;
      }
      const updated: TaskItem = {
        id: task.id,
        title: name,
        note: note.trim(),
        tag: tag,
        priority: priority,
        status: task.status,
        createdAt: task.createdAt,
        completedAt: task.completedAt,
        focusMinutes: task.focusMinutes
      };
      return updated;
    });
    this.save();
  }

  moveTask(id: string, status: TaskStatus): void {
    this.tasks = moveTaskInList(this.tasks, id, status, Date.now());
    this.save();
  }

  removeTask(id: string): void {
    this.tasks = this.tasks.filter((task: TaskItem) => task.id !== id);
    if (this.linkedTaskId === id) {
      this.linkedTaskId = '';
    }
    this.save();
  }

  findTask(id: string): TaskItem | undefined {
    return this.tasks.find((task: TaskItem) => task.id === id);
  }

  setDuration(minutes: number): void {
    if (this.timerState !== TimerState.Idle) {
      return;
    }
    this.totalSeconds = minutes * 60;
    this.remainingSeconds = minutes * 60;
  }

  startTimer(): void {
    if (this.timerState === TimerState.Running) {
      return;
    }
    const now = systemDateTime.getUptime(systemDateTime.TimeType.STARTUP);
    if (this.timerState === TimerState.Paused) {
      this.countdown.resume(now);
    } else {
      this.countdown.start(now, this.totalSeconds);
    }
    this.timerState = TimerState.Running;
    this.timerId = setInterval(() => this.tick(), 250);
  }

  private tick(): void {
    if (this.timerState !== TimerState.Running) {
      return;
    }
    const rest = this.countdown.remaining(systemDateTime.getUptime(systemDateTime.TimeType.STARTUP));
    if (this.remainingSeconds !== rest) {
      this.remainingSeconds = rest;
    }
    if (rest === 0) {
      this.finishTimer();
    }
  }

  private stopInterval(): void {
    if (this.timerId !== -1) {
      clearInterval(this.timerId);
    }
    this.timerId = -1;
  }

  private finishTimer(): void {
    this.stopInterval();
    const minutes = Math.round(this.totalSeconds / 60);
    const task = this.findTask(this.linkedTaskId);
    const record: FocusRecord = {
      id: this.createId('record'),
      taskId: this.linkedTaskId,
      taskTitle: task ? task.title : this.tr($r('app.string.core_focus_free')),
      minutes: minutes,
      finishedAt: Date.now()
    };
    this.records = [...this.records, record];
    if (task) {
      this.tasks = this.tasks.map((item: TaskItem) => {
        if (item.id !== this.linkedTaskId) {
          return item;
        }
        const updated: TaskItem = {
          id: item.id,
          title: item.title,
          note: item.note,
          tag: item.tag,
          priority: item.priority,
          status: item.status,
          createdAt: item.createdAt,
          completedAt: item.completedAt,
          focusMinutes: item.focusMinutes + minutes
        };
        return updated;
      });
    }
    this.timerState = TimerState.Idle;
    this.remainingSeconds = this.totalSeconds;
    this.finishedCount += 1;
    this.save();
  }

  pauseTimer(): void {
    if (this.timerState !== TimerState.Running) {
      return;
    }
    this.stopInterval();
    this.remainingSeconds = this.countdown.pause(systemDateTime.getUptime(systemDateTime.TimeType.STARTUP));
    if (this.remainingSeconds === 0) {
      this.finishTimer();
      return;
    }
    this.timerState = TimerState.Paused;
  }

  resetTimer(): void {
    this.stopInterval();
    this.timerState = TimerState.Idle;
    this.remainingSeconds = this.totalSeconds;
  }

  setDailyGoal(minutes: number): void {
    this.dailyGoal = minutes;
    this.save();
  }

  setThemeMode(mode: ThemeMode): void {
    this.themeMode = mode;
    this.applyTheme();
    this.save();
  }

  private applyTheme(): void {
    if (!this.context) {
      return;
    }
    let mode: ConfigurationConstant.ColorMode = ConfigurationConstant.ColorMode.COLOR_MODE_NOT_SET;
    if (this.themeMode === ThemeMode.Light) {
      mode = ConfigurationConstant.ColorMode.COLOR_MODE_LIGHT;
    } else if (this.themeMode === ThemeMode.Dark) {
      mode = ConfigurationConstant.ColorMode.COLOR_MODE_DARK;
    }
    try {
      this.context.getApplicationContext().setColorMode(mode);
    } catch (error) {
      const err = error as BusinessError;
      hilog.error(0x0000, 'AppStore', 'Failed to apply theme: %{public}s', err.message);
    }
  }

  private prepareSamples(): boolean {
    const samples = createSamples(Date.now(), (key: string): string => this.textByName(key));
    if (!samples) {
      hilog.error(0x0000, 'AppStore', 'Incomplete sample resources. Data unchanged.');
      return false;
    }
    this.resetTimer();
    this.linkedTaskId = '';
    this.tasks = samples.tasks;
    this.records = samples.records;
    return true;
  }

  restoreSamples(): void {
    if (this.store && this.prepareSamples()) {
      this.save();
    }
  }

  clearAll(): void {
    this.resetTimer();
    this.linkedTaskId = '';
    this.tasks = [];
    this.records = [];
    this.save();
  }
}
