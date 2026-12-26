import tagIds from './TagIds.json';

export enum Priority { Low = 0, Medium = 1, High = 2 }

export enum TaskStatus { Todo = 0, Doing = 1, Done = 2 }

export enum ThemeMode { System = 0, Light = 1, Dark = 2 }

export enum TimerState { Idle = 0, Running = 1, Paused = 2 }

export interface TaskItem {
  id: string;
  title: string;
  note: string;
  tag: string;
  priority: Priority;
  status: TaskStatus;
  createdAt: number;
  completedAt: number; // 0 while the task is not done
  focusMinutes: number;
}

export interface FocusRecord {
  id: string;
  taskId: string;
  taskTitle: string;
  minutes: number;
  finishedAt: number;
}

export interface AppData {
  version: number;
  tasks: TaskItem[];
  records: FocusRecord[];
  dailyGoal: number;
  themeMode: ThemeMode;
}

export const DATA_VERSION = 1;

function validTask(task: TaskItem): boolean {
  return !!task && typeof task.id === 'string' && task.id.length > 0 &&
    typeof task.title === 'string' && typeof task.note === 'string' && typeof task.tag === 'string' &&
    Number.isInteger(task.status) && task.status >= TaskStatus.Todo && task.status <= TaskStatus.Done &&
    Number.isInteger(task.priority) && task.priority >= Priority.Low && task.priority <= Priority.High &&
    Number.isFinite(task.createdAt) && Number.isFinite(task.completedAt) &&
    Number.isFinite(task.focusMinutes) && task.focusMinutes >= 0;
}

function validRecord(record: FocusRecord): boolean {
  return !!record && typeof record.id === 'string' && record.id.length > 0 &&
    typeof record.taskId === 'string' && typeof record.taskTitle === 'string' &&
    Number.isFinite(record.minutes) && record.minutes >= 0 && Number.isFinite(record.finishedAt);
}

// The wall clock can repeat after a restart. Preserve links to deleted tasks as well.
export function uniqueItemId(base: string, tasks: TaskItem[], records: FocusRecord[]): string {
  const used = new Set<string>();
  tasks.forEach((task: TaskItem) => {
    used.add(task.id);
  });
  records.forEach((record: FocusRecord) => {
    used.add(record.id);
    used.add(record.taskId);
  });
  let candidate = base;
  let suffix = 0;
  while (used.has(candidate)) {
    suffix += 1;
    candidate = `${base}-${suffix}`;
  }
  return candidate;
}

export function decodeAppData(text: string): AppData | undefined {
  try {
    const data = JSON.parse(text) as AppData;
    if (data && data.version === DATA_VERSION && Array.isArray(data.tasks) && Array.isArray(data.records) &&
      Number.isFinite(data.dailyGoal) && data.dailyGoal > 0 && Number.isInteger(data.themeMode) &&
      data.themeMode >= ThemeMode.System && data.themeMode <= ThemeMode.Dark &&
      data.tasks.every(validTask) && data.records.every(validRecord) &&
      new Set<string>(data.tasks.map((task: TaskItem): string => task.id)).size === data.tasks.length &&
      new Set<string>(data.records.map((record: FocusRecord): string => record.id)).size === data.records.length) {
      return data;
    }
  } catch {
    // Invalid JSON must never be treated as a missing Preferences key.
  }
  return undefined;
}

export interface DayValue {
  label: string;
  dayStart: number;
  value: number;
}

export const PRIORITY_NAMES: string[] = ['low', 'medium', 'high'];

export const STATUS_NAMES: string[] = ['todo', 'doing', 'done'];

// Version 1 stores these exact identifiers in Preferences. Only the display labels are localized.
export const TAG_NAMES: string[] = [tagIds.work, tagIds.study, tagIds.life, tagIds.health];

export function priorityColor(priority: Priority): Resource {
  if (priority === Priority.High) {
    return $r('app.color.danger');
  }
  if (priority === Priority.Medium) {
    return $r('app.color.warning');
  }
  return $r('app.color.success');
}
