import { FocusRecord, Priority, TaskItem, TaskStatus } from './Models';
import { addDays, startOfDay } from './TaskLogic';

const HOUR = 3600000;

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

export function createSampleTasks(now: number): TaskItem[] {
  const day = startOfDay(now);
  return [
    sampleTask(1, '完成季度产品方案', '整理竞品分析与路线图', '工作', Priority.High, TaskStatus.Doing, now - 1 * 5 * HOUR, 0, 50),
    sampleTask(2, '修复登录页闪退', '复现步骤见工单', '工作', Priority.High, TaskStatus.Todo, now - 2 * 5 * HOUR, 0, 0),
    sampleTask(3, '阅读《设计心理学》第三章', '记录三个关键概念', '学习', Priority.Medium, TaskStatus.Doing,
      now - 3 * 5 * HOUR, 0, 25),
    sampleTask(4, '准备周会演示', '控制在十页以内', '工作', Priority.Medium, TaskStatus.Todo, now - 4 * 5 * HOUR, 0, 0),
    sampleTask(5, '夜跑五公里', '配速六分半', '健康', Priority.Low, TaskStatus.Todo, now - 5 * 5 * HOUR, 0, 0),
    sampleTask(6, '给绿植浇水', '', '生活', Priority.Low, TaskStatus.Todo, now - 6 * 5 * HOUR, 0, 0),
    sampleTask(7, '学习 ArkUI 动画', '显式动画与转场', '学习', Priority.High, TaskStatus.Done, now - 7 * 5 * HOUR, day + 1, 75),
    sampleTask(8, '预约体检', '', '健康', Priority.Medium, TaskStatus.Done, now - 8 * 5 * HOUR, day + 2, 0),
    sampleTask(9, '整理照片', '按年份归档', '生活', Priority.Low, TaskStatus.Done, now - 9 * 5 * HOUR,
      addDays(day, -1) + HOUR, 25)
  ];
}

export function createSampleRecords(now: number): FocusRecord[] {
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
      taskTitle: '示例专注',
      minutes: minutes,
      finishedAt: addDays(day, -i) + 1
    };
    result.push(record);
  }
  return result;
}
