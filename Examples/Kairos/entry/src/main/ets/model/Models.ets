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

export interface DayValue {
  label: string;
  dayStart: number;
  value: number;
}

export const PRIORITY_NAMES: string[] = ['低', '中', '高'];

export const STATUS_NAMES: string[] = ['待办', '进行中', '已完成'];

export const TAG_NAMES: string[] = ['工作', '学习', '生活', '健康'];

export function priorityColor(priority: Priority): Resource {
  if (priority === Priority.High) {
    return $r('app.color.danger');
  }
  if (priority === Priority.Medium) {
    return $r('app.color.warning');
  }
  return $r('app.color.success');
}
