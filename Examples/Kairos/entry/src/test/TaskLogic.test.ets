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
  FocusCountdown,
  formatClock,
  heatLevel
} from '../main/ets/model/TaskLogic';
import {
  AppData,
  DATA_VERSION,
  decodeAppData,
  DayValue,
  FocusRecord,
  Priority,
  TaskItem,
  TaskStatus,
  ThemeMode,
  uniqueItemId
} from '../main/ets/model/Models';
import { createSampleRecords, createSamples, createSampleTasks } from '../main/ets/model/SampleData';
import { SaveQueue } from '../main/ets/model/SaveQueue';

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

function englishTag(tag: string): string {
  return tag === '工作' ? 'Work' : tag;
}

export default function taskLogicTest() {
  describe('TaskLogicSuite', () => {
    it('focusPauseKeepsFractionalSecondsAndDeadline', 0, () => {
      const timer = new FocusCountdown();
      timer.start(1000, 60);
      expect(timer.pause(60750)).assertEqual(1);
      timer.resume(100000);
      expect(timer.remaining(100249)).assertEqual(1);
      expect(timer.pause(100250)).assertEqual(0);
      timer.start(100251, 60);
      expect(timer.remaining(100251)).assertEqual(60);
      expect(timer.remaining(200000)).assertEqual(0);
    });

    it('repeatedClockDoesNotReuseSavedIds', 0, () => {
      const task = createTask('task-100-1', 'A', Priority.Low, TaskStatus.Todo, 100, 0);
      const record = createRecord('record-100-1', 5, 100);
      record.taskId = 'task-100-1-1';
      expect(uniqueItemId('task-100-1', [task], [record])).assertEqual('task-100-1-2');
      expect(uniqueItemId('record-100-1', [task], [record])).assertEqual('record-100-1-1');
      expect(uniqueItemId('task-101-1', [task], [record])).assertEqual('task-101-1');
    });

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

    it('filterMatchesStoredAndTranslatedTags', 0, () => {
      const list: TaskItem[] = [
        createTask('a', 'Alpha', Priority.High, TaskStatus.Todo, 1, 0),
        createTask('b', 'Beta', Priority.Low, TaskStatus.Todo, 2, 0),
        createTask('c', 'Gamma', Priority.High, TaskStatus.Doing, 3, 0)
      ];
      const matches: TaskItem[] = filterTasks(list, TaskStatus.Todo, ' wOrK ', Priority.High, englishTag);
      expect(matches.length).assertEqual(1);
      expect(matches[0].id).assertEqual('a');
      expect(matches[0].tag).assertEqual('工作');
      expect(filterTasks(list, TaskStatus.Todo, '工作', -1, englishTag).length).assertEqual(2);
      expect(filterTasks(list, TaskStatus.Todo, 'Work', -1).length).assertEqual(0);
    });

    it('translatedSearchPreservesUserTextAndCustomTags', 0, () => {
      const task: TaskItem = createTask('a', '工作 Report', Priority.Low, TaskStatus.Todo, 1, 0);
      task.note = '备注 Appendix';
      task.tag = '自定义';
      expect(filterTasks([task], TaskStatus.Todo, 'report', -1, englishTag).length).assertEqual(1);
      expect(filterTasks([task], TaskStatus.Todo, 'appendix', -1, englishTag).length).assertEqual(1);
      expect(filterTasks([task], TaskStatus.Todo, '自定义', -1, englishTag).length).assertEqual(1);
      expect(task.title).assertEqual('工作 Report');
      expect(task.note).assertEqual('备注 Appendix');
      expect(task.tag).assertEqual('自定义');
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
      expect(labels).assertEqual('Mon,Tue,today');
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

    it('savedDataRoundTripsIncludingEmptyLists', 0, () => {
      const data: AppData = {
        version: DATA_VERSION,
        tasks: [createTask('task', 'My task', Priority.High, TaskStatus.Todo, NOW, 0)],
        records: [createRecord('record', 25, NOW)],
        dailyGoal: 90,
        themeMode: ThemeMode.Dark
      };
      const loaded = decodeAppData(JSON.stringify(data));
      expect(loaded?.tasks[0].title).assertEqual('My task');
      expect(loaded?.records[0].minutes).assertEqual(25);
      data.tasks = [];
      data.records = [];
      expect(decodeAppData(JSON.stringify(data))?.tasks.length).assertEqual(0);
    });

    it('rejectsDuplicateSavedIdentities', 0, () => {
      const task = createTask('shared', 'One', Priority.Low, TaskStatus.Todo, NOW, 0);
      const record = createRecord('shared', 5, NOW);
      const data: AppData = {
        version: DATA_VERSION,
        tasks: [task],
        records: [record],
        dailyGoal: 90,
        themeMode: ThemeMode.System
      };
      expect(decodeAppData(JSON.stringify(data)) !== undefined).assertEqual(true);
      data.tasks.push(createTask('shared', 'Two', Priority.High, TaskStatus.Doing, NOW, 0));
      expect(decodeAppData(JSON.stringify(data)) === undefined).assertEqual(true);
      data.tasks = [task];
      data.records.push(createRecord('shared', 15, NOW));
      expect(decodeAppData(JSON.stringify(data)) === undefined).assertEqual(true);
    });

    it('rejectsBrokenAndUnsupportedPreferences', 0, () => {
      expect(decodeAppData('') === undefined).assertEqual(true);
      expect(decodeAppData('{') === undefined).assertEqual(true);
      expect(decodeAppData('null') === undefined).assertEqual(true);
      const data: AppData = {
        version: DATA_VERSION + 1,
        tasks: [],
        records: [],
        dailyGoal: 90,
        themeMode: ThemeMode.System
      };
      expect(decodeAppData(JSON.stringify(data)) === undefined).assertEqual(true);
      data.version = DATA_VERSION;
      data.records = [createRecord('record', -1, NOW)];
      expect(decodeAppData(JSON.stringify(data)) === undefined).assertEqual(true);
      data.records = [];
      data.tasks = [createTask('', 'Missing ID', Priority.High, TaskStatus.Todo, NOW, 0)];
      expect(decodeAppData(JSON.stringify(data)) === undefined).assertEqual(true);
    });

    it('retryKeepsEditsAfterPutAndFlushErrors', 0, async () => {
      let title = 'First edit';
      const writes: string[] = [];
      const failures: boolean[] = [];
      const saves = new SaveQueue((): Promise<void> => {
        writes.push(title);
        if (writes.length === 1) {
          throw new Error('putSync failed');
        }
        if (writes.length === 2) {
          return Promise.reject(new Error('flush failed'));
        }
        return Promise.resolve();
      }, (error: Error | undefined) => {
        failures.push(error !== undefined);
      });
      await saves.save();
      expect(saves.pending).assertEqual(true);
      title = 'Latest edit';
      await saves.save();
      expect(saves.pending).assertEqual(true);
      await saves.retry();
      expect(saves.pending).assertEqual(false);
      await saves.retry();
      expect(writes.join(',')).assertEqual('First edit,Latest edit,Latest edit');
      expect(failures.join(',')).assertEqual('true,true,false');
    });

    it('editsDuringFlushAreSavedInOrder', 0, async () => {
      let title = 'First';
      const writes: string[] = [];
      const failures: boolean[] = [];
      const saves = new SaveQueue((): Promise<void> => {
        writes.push(title);
        return Promise.resolve();
      }, (error: Error | undefined) => {
        failures.push(error !== undefined);
      });
      const first = saves.save();
      title = 'Second';
      const second = saves.save();
      title = 'Latest';
      const latest = saves.save();
      expect(writes.length).assertEqual(1);
      expect(saves.pending).assertEqual(true);
      await first;
      await second;
      await latest;
      expect(writes.join(',')).assertEqual('First,Latest');
      expect(failures.join(',')).assertEqual('false');
      expect(saves.pending).assertEqual(false);
    });

    it('sampleCreationRequiresAllTranslations', 0, () => {
      const incomplete = createSamples(NOW, (key: string): string => key === 'core_sample_note_7' ? '' : 'OK');
      const fallback = createSamples(NOW, (key: string): string => key === 'core_sample_title_3' ? key : 'OK');
      const missingFocus = createSamples(NOW, (key: string): string => key === 'core_sample_focus' ? '' : 'OK');
      expect(incomplete === undefined).assertEqual(true);
      expect(fallback === undefined).assertEqual(true);
      expect(missingFocus === undefined).assertEqual(true);
      expect(createSamples(NOW, (key: string): string => 'Translated ' + key)?.tasks.length).assertEqual(9);
    });

    it('samplesAreConsistent', 0, () => {
      const tasks: TaskItem[] = createSampleTasks(NOW, (key: string): string => 'Translated ' + key);
      const records: FocusRecord[] = createSampleRecords(NOW, 'Sample focus');
      expect(tasks.length).assertEqual(9);
      expect(tasks[0].title).assertEqual('Translated core_sample_title_1');
      expect(tasks[0].note).assertEqual('Translated core_sample_note_1');
      expect(tasks[0].tag).assertEqual('工作');
      expect(tasks[5].note).assertEqual('');
      expect(records[0].taskTitle).assertEqual('Sample focus');
      expect(completedOn(tasks, NOW)).assertEqual(2);
      expect(focusMinutesOn(records, NOW)).assertEqual(50);
      expect(streakDays(records, NOW)).assertEqual(5);
    });
  });
}
