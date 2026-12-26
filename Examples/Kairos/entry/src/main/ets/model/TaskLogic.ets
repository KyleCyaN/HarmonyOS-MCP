import { DayValue, FocusRecord, TaskItem, TaskStatus } from './Models';

export function startOfDay(time: number): number {
  const date = new Date(time);
  date.setHours(0, 0, 0, 0);
  return date.getTime();
}

export function addDays(dayStart: number, days: number): number {
  const date = new Date(dayStart);
  date.setDate(date.getDate() + days);
  return date.getTime();
}

export function filterTasks(tasks: TaskItem[], status: TaskStatus, keyword: string, priority: number,
  displayTag?: (tag: string) => string): TaskItem[] {
  const key = keyword.trim().toLowerCase();
  const list = tasks.filter((task: TaskItem) => {
    if (task.status !== status) {
      return false;
    }
    if (priority >= 0 && task.priority !== priority) {
      return false;
    }
    if (key.length === 0) {
      return true;
    }
    return task.title.toLowerCase().includes(key) || task.note.toLowerCase().includes(key) ||
      task.tag.toLowerCase().includes(key) || (displayTag !== undefined && displayTag(task.tag).toLowerCase().includes(key));
  });
  list.sort((a: TaskItem, b: TaskItem) => {
    if (status === TaskStatus.Done) {
      return b.completedAt - a.completedAt;
    }
    if (b.priority !== a.priority) {
      return b.priority - a.priority;
    }
    return b.createdAt - a.createdAt;
  });
  return list;
}

export function moveTask(tasks: TaskItem[], id: string, status: TaskStatus, now: number): TaskItem[] {
  return tasks.map((task: TaskItem) => {
    if (task.id !== id || task.status === status) {
      return task;
    }
    const moved: TaskItem = {
      id: task.id,
      title: task.title,
      note: task.note,
      tag: task.tag,
      priority: task.priority,
      status: status,
      createdAt: task.createdAt,
      completedAt: status === TaskStatus.Done ? now : 0,
      focusMinutes: task.focusMinutes
    };
    return moved;
  });
}

export function completedOn(tasks: TaskItem[], time: number): number {
  const day = startOfDay(time);
  return tasks.filter((task: TaskItem) => task.status === TaskStatus.Done && startOfDay(task.completedAt) === day).length;
}

export function focusMinutesOn(records: FocusRecord[], time: number): number {
  const day = startOfDay(time);
  let total = 0;
  records.forEach((record: FocusRecord) => {
    if (startOfDay(record.finishedAt) === day) {
      total += record.minutes;
    }
  });
  return total;
}

export function lastDays(records: FocusRecord[], now: number, count: number): DayValue[] {
  const weekNames: string[] = ['Sun', 'Mon', 'Tue', 'Wed', 'Thu', 'Fri', 'Sat'];
  const result: DayValue[] = [];
  const today = startOfDay(now);
  for (let i = count - 1; i >= 0; i--) {
    const dayStart = addDays(today, -i);
    const label = i === 0 ? 'today' : weekNames[new Date(dayStart).getDay()];
    const item: DayValue = {
      label: label,
      dayStart: dayStart,
      value: focusMinutesOn(records, dayStart)
    };
    result.push(item);
  }
  return result;
}

export function streakDays(records: FocusRecord[], now: number): number {
  let day = startOfDay(now);
  if (focusMinutesOn(records, day) === 0) {
    day = addDays(day, -1);
  }
  let count = 0;
  while (focusMinutesOn(records, day) > 0) {
    count++;
    day = addDays(day, -1);
  }
  return count;
}

export function completionRate(tasks: TaskItem[]): number {
  if (tasks.length === 0) {
    return 0;
  }
  let done = 0;
  tasks.forEach((task: TaskItem) => {
    if (task.status === TaskStatus.Done) {
      done++;
    }
  });
  return Math.round(done * 100 / tasks.length);
}

// Monotonic milliseconds include sleep. Retain the fractional second during a pause.
export class FocusCountdown {
  private deadline: number = 0;
  private pausedMs: number = 0;

  start(now: number, totalSeconds: number): void {
    this.deadline = now + totalSeconds * 1000;
  }

  remaining(now: number): number {
    return Math.max(0, Math.ceil((this.deadline - now) / 1000));
  }

  pause(now: number): number {
    this.pausedMs = Math.max(0, this.deadline - now);
    return this.remaining(now);
  }

  resume(now: number): void {
    this.deadline = now + this.pausedMs;
  }
}

export function formatClock(seconds: number): string {
  const safe = Math.max(0, Math.floor(seconds));
  const minutes = Math.floor(safe / 60).toString().padStart(2, '0');
  const rest = (safe % 60).toString().padStart(2, '0');
  return `${minutes}:${rest}`;
}

export function heatLevel(minutes: number): number {
  if (minutes <= 0) {
    return 0;
  }
  if (minutes < 30) {
    return 1;
  }
  if (minutes < 60) {
    return 2;
  }
  if (minutes < 100) {
    return 3;
  }
  return 4;
}
