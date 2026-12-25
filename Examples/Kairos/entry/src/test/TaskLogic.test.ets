import { describe, it, expect } from '@ohos/hypium';
import {
  startOfDay,
  addDays,
  filterTasks,
  moveTask,
  completedOn,
  focusMinutesOn,
  lastDays,
  streakDays,
  completionRate,
  formatClock,
  heatLevel
} from '../main/ets/model/TaskLogic';
import {
  DayValue,
  FocusRecord,
  Priority,
  TaskItem,
  TaskStatus
} from '../main/ets/model/Models';
import { createSampleRecords, createSampleTasks } from '../main/ets/model/SampleData';

// Winter date: the engine for local tests on Windows ignores daylight saving time.
const NOW: number = new Date(2026, 0, 21, 15, 30, 0).getTime();
const HOUR: number = 3600000;
const DAY: number = 24 * HOUR;

function createTask(id: string, title: string, priority: Priority, status: TaskStatus,
  createdAt: number, completedAt: number): TaskItem {
  const task: TaskItem = {
    id: id,
    title: title,
    note: '',
    tag: '工作',
    priority: priority,
    status: status,
    createdAt: createdAt,
    completedAt: completedAt,
    focusMinutes: 0
  };
  return task;
}

function createRecord(id: string, minutes: number, finishedAt: number): FocusRecord {
  const record: FocusRecord = {
    id: id,
    taskId: '',
    taskTitle: '',
    minutes: minutes,
    finishedAt: finishedAt
  };
  return record;
}

export default function taskLogicTest() {
  describe('TaskLogicSuite', () => {
    it('startOfDayRemovesTheTime', 0, () => {
      expect(startOfDay(NOW)).assertEqual(new Date(2026, 0, 21).getTime());
    });

    it('addDaysCrossesTheMonth', 0, () => {
      expect(addDays(new Date(2026, 0, 31).getTime(), 1)).assertEqual(new Date(2026, 1, 1).getTime());
    });

    it('filterSortsByPriorityThenAge', 0, () => {
      const a: TaskItem = createTask('a', 'A', Priority.Low, TaskStatus.Todo, 3, 0);
      const b: TaskItem = createTask('b', 'B', Priority.High, TaskStatus.Todo, 1, 0);
      const c: TaskItem = createTask('c', 'C', Priority.High, TaskStatus.Todo, 2, 0);
      const d: TaskItem = createTask('d', 'D', Priority.High, TaskStatus.Doing, 0, 0);
      const list: TaskItem[] = [a, b, c, d];
      const result: TaskItem[] = filterTasks(list, TaskStatus.Todo, '', -1);
      const ids: string = result.map((item: TaskItem): string => item.id).join(',');
      expect(ids).assertEqual('c,b,a');
      const inputIds: string = list.map((item: TaskItem): string => item.id).join(',');
      expect(inputIds).assertEqual('a,b,c,d');
    });

    it('filterUsesKeywordAndPriority', 0, () => {
      const alpha: TaskItem = createTask('a', 'Alpha', Priority.High, TaskStatus.Todo, 1, 0);
      const beta: TaskItem = createTask('b', 'beta', Priority.Low, TaskStatus.Todo, 2, 0);
      const list: TaskItem[] = [alpha, beta];
      expect(filterTasks(list, TaskStatus.Todo, ' ALPHA ', -1).length).assertEqual(1);
      expect(filterTasks(list, TaskStatus.Todo, '工作', -1).length).assertEqual(2);
      const byLow: TaskItem[] = filterTasks(list, TaskStatus.Todo, '', 0);
      expect(byLow.length).assertEqual(1);
      expect(byLow[0].title).assertEqual('beta');
      expect(filterTasks(list, TaskStatus.Todo, 'zzz', -1).length).assertEqual(0);
    });

    it('moveTaskSetsAndClearsTheTime', 0, () => {
      const task: TaskItem = createTask('a', 'A', Priority.High, TaskStatus.Todo, 1, 0);
      const done: TaskItem = moveTask([task], 'a', TaskStatus.Done, NOW)[0];
      expect(done.status).assertEqual(TaskStatus.Done);
      expect(done.completedAt).assertEqual(NOW);
      expect(task.status).assertEqual(TaskStatus.Todo);
      const doing: TaskItem = moveTask([done], 'a', TaskStatus.Doing, NOW)[0];
      expect(doing.completedAt).assertEqual(0);
    });

    it('completedOnCountsOnlyThatDay', 0, () => {
      const today: TaskItem = createTask('a', 'A', Priority.High, TaskStatus.Done, 1, NOW);
      const yesterday: TaskItem = createTask('b', 'B', Priority.High, TaskStatus.Done, 1, NOW - 24 * HOUR);
      const todo: TaskItem = createTask('c', 'C', Priority.High, TaskStatus.Todo, 1, 0);
      const list: TaskItem[] = [today, yesterday, todo];
      expect(completedOn(list, NOW)).assertEqual(1);
    });

    it('focusMinutesAddsRecordsOfTheDay', 0, () => {
      const records: FocusRecord[] = [
        createRecord('r1', 25, NOW),
        createRecord('r2', 45, NOW),
        createRecord('r3', 60, NOW - 24 * HOUR)
      ];
      expect(focusMinutesOn(records, NOW)).assertEqual(70);
    });

    it('lastDaysEndsToday', 0, () => {
      const records: FocusRecord[] = [
        createRecord('r1', 25, NOW),
        createRecord('r2', 50, NOW - 2 * DAY)
      ];
      const days: DayValue[] = lastDays(records, NOW, 3);
      expect(days.length).assertEqual(3);
      const values: string = days.map((day: DayValue): string => `${day.value}`).join(',');
      expect(values).assertEqual('50,0,25');
      const labels: string = days.map((day: DayValue): string => day.label).join(',');
      expect(labels).assertEqual('周一,周二,今天');
    });

    it('streakKeepsRunningBeforeTheFirstSession', 0, () => {
      const records: FocusRecord[] = [
        createRecord('r1', 25, NOW - DAY),
        createRecord('r2', 25, NOW - 2 * DAY)
      ];
      expect(streakDays(records, NOW)).assertEqual(2);
      const withToday: FocusRecord[] = [
        createRecord('r1', 25, NOW - DAY),
        createRecord('r2', 25, NOW - 2 * DAY),
        createRecord('r3', 25, NOW)
      ];
      expect(streakDays(withToday, NOW)).assertEqual(3);
      const empty: FocusRecord[] = [];
      expect(streakDays(empty, NOW)).assertEqual(0);
      const threeDaysAgo: FocusRecord[] = [createRecord('r1', 25, NOW - 3 * DAY)];
      expect(streakDays(threeDaysAgo, NOW)).assertEqual(0);
    });

    it('completionRateRounds', 0, () => {
      const empty: TaskItem[] = [];
      expect(completionRate(empty)).assertEqual(0);
      const list: TaskItem[] = [
        createTask('a', 'A', Priority.High, TaskStatus.Done, 1, NOW),
        createTask('b', 'B', Priority.High, TaskStatus.Todo, 1, 0),
        createTask('c', 'C', Priority.High, TaskStatus.Doing, 1, 0)
      ];
      expect(completionRate(list)).assertEqual(33);
    });

    it('formatClockPads', 0, () => {
      expect(formatClock(0)).assertEqual('00:00');
      expect(formatClock(65)).assertEqual('01:05');
      expect(formatClock(3600)).assertEqual('60:00');
      expect(formatClock(-5)).assertEqual('00:00');
    });

    it('heatLevelHasFiveSteps', 0, () => {
      expect(heatLevel(0)).assertEqual(0);
      expect(heatLevel(1)).assertEqual(1);
      expect(heatLevel(29)).assertEqual(1);
      expect(heatLevel(30)).assertEqual(2);
      expect(heatLevel(59)).assertEqual(2);
      expect(heatLevel(60)).assertEqual(3);
      expect(heatLevel(99)).assertEqual(3);
      expect(heatLevel(100)).assertEqual(4);
    });

    it('samplesAreConsistent', 0, () => {
      const tasks: TaskItem[] = createSampleTasks(NOW);
      const records: FocusRecord[] = createSampleRecords(NOW);
      expect(tasks.length).assertEqual(9);
      expect(completedOn(tasks, NOW)).assertEqual(2);
      expect(focusMinutesOn(records, NOW)).assertEqual(50);
      expect(streakDays(records, NOW)).assertEqual(5);
    });
  });
}
