import { FocusRecord, Priority, TAG_NAMES, TaskItem, TaskStatus } from './Models';
import { addDays, startOfDay } from './TaskLogic';

const HOUR = 3600000;

export interface SampleSet {
  tasks: TaskItem[];
  records: FocusRecord[];
}

export function createSamples(now: number, lookup: (key: string) => string): SampleSet | undefined {
  let complete = true;
  const read = (key: string): string => {
    const value = lookup(key);
    if (value.trim().length === 0 || value === key) {
      complete = false;
    }
    return value;
  };
  const tasks = createSampleTasks(now, read);
  const focus = read('core_sample_focus');
  if (!complete) {
    return undefined;
  }
  const samples: SampleSet = { tasks: tasks, records: createSampleRecords(now, focus) };
  return samples;
}

function sampleTask(index: number, title: string, note: string, tag: string, priority: Priority, status: TaskStatus,
  createdAt: number, completedAt: number, focusMinutes: number): TaskItem {
  const task: TaskItem = {
    id: `sample-${index}`,
    title: title,
    note: note,
    tag: tag,
    priority: priority,
    status: status,
    createdAt: createdAt,
    completedAt: completedAt,
    focusMinutes: focusMinutes
  };
  return task;
}

export function createSampleTasks(now: number, sampleText: (key: string) => string): TaskItem[] {
  const day = startOfDay(now);
  return [
    sampleTask(1, sampleText('core_sample_title_1'), sampleText('core_sample_note_1'), TAG_NAMES[0],
      Priority.High, TaskStatus.Doing, now - 1 * 5 * HOUR, 0, 50),
    sampleTask(2, sampleText('core_sample_title_2'), sampleText('core_sample_note_2'), TAG_NAMES[0],
      Priority.High, TaskStatus.Todo, now - 2 * 5 * HOUR, 0, 0),
    sampleTask(3, sampleText('core_sample_title_3'), sampleText('core_sample_note_3'), TAG_NAMES[1],
      Priority.Medium, TaskStatus.Doing, now - 3 * 5 * HOUR, 0, 25),
    sampleTask(4, sampleText('core_sample_title_4'), sampleText('core_sample_note_4'), TAG_NAMES[0],
      Priority.Medium, TaskStatus.Todo, now - 4 * 5 * HOUR, 0, 0),
    sampleTask(5, sampleText('core_sample_title_5'), sampleText('core_sample_note_5'), TAG_NAMES[3],
      Priority.Low, TaskStatus.Todo, now - 5 * 5 * HOUR, 0, 0),
    sampleTask(6, sampleText('core_sample_title_6'), '', TAG_NAMES[2],
      Priority.Low, TaskStatus.Todo, now - 6 * 5 * HOUR, 0, 0),
    sampleTask(7, sampleText('core_sample_title_7'), sampleText('core_sample_note_7'), TAG_NAMES[1],
      Priority.High, TaskStatus.Done, now - 7 * 5 * HOUR, day + 1, 75),
    sampleTask(8, sampleText('core_sample_title_8'), '', TAG_NAMES[3],
      Priority.Medium, TaskStatus.Done, now - 8 * 5 * HOUR, day + 2, 0),
    sampleTask(9, sampleText('core_sample_title_9'), sampleText('core_sample_note_9'), TAG_NAMES[2],
      Priority.Low, TaskStatus.Done, now - 9 * 5 * HOUR,
      addDays(day, -1) + HOUR, 25)
  ];
}

export function createSampleRecords(now: number, sampleTitle: string): FocusRecord[] {
  const pattern: number[] = [50, 75, 25, 100, 45, 0, 60, 90, 25, 50, 120, 0, 0, 70];
  const result: FocusRecord[] = [];
  const day = startOfDay(now);
  for (let i = 0; i < 84; i++) {
    let minutes = pattern[i % pattern.length];
    if (i > 13 && i % 9 === 0) {
      minutes = 0;
    }
    if (minutes === 0) {
      continue;
    }
    const record: FocusRecord = {
      id: `sample-record-${i}`,
      taskId: '',
      taskTitle: sampleTitle,
      minutes: minutes,
      finishedAt: addDays(day, -i) + 1
    };
    result.push(record);
  }
  return result;
}
