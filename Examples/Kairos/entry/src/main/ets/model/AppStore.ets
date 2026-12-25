import { common, ConfigurationConstant } from '@kit.AbilityKit';
import { preferences } from '@kit.ArkData';
import { hilog } from '@kit.PerformanceAnalysisKit';
import { BusinessError } from '@kit.BasicServicesKit';
import { AppData, FocusRecord, Priority, TaskItem, TaskStatus, ThemeMode, TimerState } from './Models';
import { moveTask as moveTaskInList } from './TaskLogic';
import { createSampleRecords, createSampleTasks } from './SampleData';

const STORE_NAME = 'kairos';
const DATA_KEY = 'data';
const DATA_VERSION = 1;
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
  private endTime: number = 0;
  private nextId: number = 0;

  load(context: common.UIAbilityContext): void {
    this.context = context;
    try {
      const options: preferences.Options = { name: STORE_NAME };
      this.store = preferences.getPreferencesSync(context, options);
      const text = this.store.getSync(DATA_KEY, '') as string;
      if (text.length > 0) {
        const data: AppData = JSON.parse(text) as AppData;
        if (data.version === DATA_VERSION) {
          this.tasks = data.tasks;
          this.records = data.records;
          this.dailyGoal = data.dailyGoal;
          this.themeMode = data.themeMode;
          this.applyTheme();
          return;
        }
      }
    } catch (error) {
      const err = error as BusinessError;
      hilog.error(0x0000, 'AppStore', 'Failed to load data: %{public}s', err.message);
    }
    this.restoreSamples();
    this.applyTheme();
  }

  private save(): void {
    if (!this.store) {
      return;
    }
    try {
      const data: AppData = {
        version: DATA_VERSION,
        tasks: this.tasks,
        records: this.records,
        dailyGoal: this.dailyGoal,
        themeMode: this.themeMode
      };
      this.store.putSync(DATA_KEY, JSON.stringify(data));
      this.store.flush().catch((error: BusinessError) => {
        hilog.error(0x0000, 'AppStore', 'Failed to flush data: %{public}s', error.message);
      });
    } catch (error) {
      const err = error as BusinessError;
      hilog.error(0x0000, 'AppStore', 'Failed to save data: %{public}s', err.message);
    }
  }

  private createId(prefix: string): string {
    this.nextId += 1;
    return `${prefix}-${Date.now()}-${this.nextId}`;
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
    this.endTime = Date.now() + this.remainingSeconds * 1000;
    this.timerState = TimerState.Running;
    this.timerId = setInterval(() => this.tick(), 250);
  }

  private tick(): void {
    const rest = Math.max(0, Math.ceil((this.endTime - Date.now()) / 1000));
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
      taskTitle: task ? task.title : '自由专注',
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
    this.remainingSeconds = Math.max(1, Math.ceil((this.endTime - Date.now()) / 1000));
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

  restoreSamples(): void {
    this.resetTimer();
    this.linkedTaskId = '';
    const now = Date.now();
    this.tasks = createSampleTasks(now);
    this.records = createSampleRecords(now);
    this.save();
  }

  clearAll(): void {
    this.resetTimer();
    this.linkedTaskId = '';
    this.tasks = [];
    this.records = [];
    this.save();
  }
}
