import { AppStore } from '../model/AppStore';
import { FocusRecord, TaskItem, TaskStatus, TimerState } from '../model/Models';
import { formatClock, startOfDay } from '../model/TaskLogic';

const DURATIONS: number[] = [1, 15, 25, 45, 60];

@ComponentV2
export struct FocusView {
  @Param wide: boolean = true;
  @Local store: AppStore = AppStore.instance;

  percent(): number {
    if (this.store.totalSeconds <= 0) {
      return 0;
    }
    return (this.store.totalSeconds - this.store.remainingSeconds) * 100 / this.store.totalSeconds;
  }

  stateText(): string {
    if (this.store.timerState === TimerState.Running) {
      return '专注中';
    }
    if (this.store.timerState === TimerState.Paused) {
      return '已暂停';
    }
    return '准备开始';
  }

  openTasks(): TaskItem[] {
    const result: TaskItem[] = [];
    for (const item of this.store.tasks) {
      if (item.status !== TaskStatus.Done) {
        result.push(item);
      }
    }
    return result;
  }

  linkedTitle(): string {
    const task: TaskItem | undefined = this.store.findTask(this.store.linkedTaskId);
    if (task === undefined) {
      return '自由专注';
    }
    return task.title;
  }

  todayRecords(): FocusRecord[] {
    const today: number = startOfDay(Date.now());
    const result: FocusRecord[] = [];
    for (const item of this.store.records) {
      if (startOfDay(item.finishedAt) === today) {
        result.push(item);
      }
    }
    return result.reverse().slice(0, 8);
  }

  timeText(time: number): string {
    const date: Date = new Date(time);
    const hours: string = date.getHours().toString().padStart(2, '0');
    const minutes: string = date.getMinutes().toString().padStart(2, '0');
    return `${hours}:${minutes}`;
  }

  durationChipBackground(minutes: number): ResourceColor {
    return this.store.totalSeconds === minutes * 60 ? $r('app.color.brand') : $r('app.color.bg_soft');
  }

  durationChipTextColor(minutes: number): ResourceColor {
    return this.store.totalSeconds === minutes * 60 ? $r('app.color.on_brand') : $r('app.color.text_primary');
  }

  isDurationSelected(minutes: number): boolean {
    return this.store.totalSeconds === minutes * 60;
  }

  isLinkSelected(taskId: string): boolean {
    return this.store.linkedTaskId === taskId;
  }

  linkCircleColor(taskId: string): ResourceColor {
    return this.isLinkSelected(taskId) ? $r('app.color.brand') : $r('app.color.divider');
  }

  linkTextColor(taskId: string): ResourceColor {
    return this.isLinkSelected(taskId) ? $r('app.color.brand') : $r('app.color.text_primary');
  }

  linkRowBackground(taskId: string): ResourceColor {
    return this.isLinkSelected(taskId) ? $r('app.color.brand_soft') : Color.Transparent;
  }

  linkRowId(taskId: string): string {
    return `link_${taskId.length > 0 ? taskId : 'free'}`;
  }

  isActive(): boolean {
    return this.store.timerState !== TimerState.Idle;
  }

  primaryButtonText(): string {
    return this.store.timerState === TimerState.Paused ? '继续' : '开始';
  }

  build() {
    Scroll() {
      Column({ space: 16 }) {
        Text('专注时钟')
          .fontSize(26)
          .fontWeight(FontWeight.Bold)
          .fontColor($r('app.color.text_primary'))
        if (this.wide) {
          Row({ space: 16 }) {
            Column() {
              this.timerCard()
            }
            .layoutWeight(1)
            .alignItems(HorizontalAlign.Start)
            Column({ space: 16 }) {
              this.taskCard()
              this.recordCard()
            }
            .width(340)
            .alignItems(HorizontalAlign.Start)
          }
          .width('100%')
          .alignItems(VerticalAlign.Top)
        } else {
          Column({ space: 16 }) {
            this.timerCard()
            this.taskCard()
            this.recordCard()
          }
          .width('100%')
          .alignItems(HorizontalAlign.Start)
        }
      }
      .width('100%')
      .alignItems(HorizontalAlign.Start)
      .padding(24)
    }
    .width('100%')
    .height('100%')
    .align(Alignment.Top)
    .scrollBar(BarState.Off)
  }

  @Builder
  timerCard() {
    Column({ space: 24 }) {
      Text(this.linkedTitle())
        .fontSize(16)
        .fontWeight(FontWeight.Medium)
        .fontColor($r('app.color.text_primary'))
        .maxLines(1)
        .textOverflow({ overflow: TextOverflow.Ellipsis })
        .id('focus_task')
      Stack() {
        Progress({ value: this.percent(), total: 100, type: ProgressType.Ring })
          .width(260)
          .height(260)
          .color($r('app.color.brand'))
          .backgroundColor($r('app.color.bg_soft'))
          .style({ strokeWidth: 16 })
        Column({ space: 4 }) {
          Text(formatClock(this.store.remainingSeconds))
            .fontSize(52)
            .fontWeight(FontWeight.Bold)
            .fontColor($r('app.color.text_primary'))
            .id('focus_clock')
          Text(this.stateText())
            .fontSize(13)
            .fontColor($r('app.color.text_secondary'))
            .id('focus_state')
        }
        .alignItems(HorizontalAlign.Center)
      }
      .width(260)
      .height(260)
      Row({ space: 8 }) {
        ForEach(DURATIONS, (minutes: number) => {
          Text(`${minutes} 分`)
            .fontSize(13)
            .height(32)
            .padding({ left: 14, right: 14 })
            .borderRadius(16)
            .backgroundColor(this.durationChipBackground(minutes))
            .fontColor(this.durationChipTextColor(minutes))
            .opacity(this.store.timerState === TimerState.Idle ? 1 : 0.5)
            .id(`duration_${minutes}`)
            .onClick(() => {
              this.store.setDuration(minutes);
            })
        }, (minutes: number) => `${minutes}-${this.store.totalSeconds}-${this.store.timerState}`)
      }
      .justifyContent(FlexAlign.Center)
      Row({ space: 12 }) {
        if (this.store.timerState === TimerState.Running) {
          Button('暂停')
            .width(120)
            .height(44)
            .fontSize(16)
            .backgroundColor($r('app.color.brand'))
            .fontColor($r('app.color.on_brand'))
            .id('focus_pause')
            .onClick(() => {
              this.store.pauseTimer();
            })
        } else {
          Button(this.primaryButtonText())
            .width(120)
            .height(44)
            .fontSize(16)
            .backgroundColor($r('app.color.brand'))
            .fontColor($r('app.color.on_brand'))
            .id('focus_start')
            .onClick(() => {
              this.store.startTimer();
            })
        }
        if (this.isActive()) {
          Button('放弃')
            .width(120)
            .height(44)
            .fontSize(16)
            .backgroundColor($r('app.color.bg_soft'))
            .fontColor($r('app.color.danger'))
            .id('focus_reset')
            .onClick(() => {
              this.store.resetTimer();
            })
        }
      }
      .justifyContent(FlexAlign.Center)
      if (this.store.finishedCount > 0) {
        Text(`本次已完成 ${this.store.finishedCount} 轮专注`)
          .fontSize(13)
          .fontColor($r('app.color.success'))
          .id('focus_finished')
      }
    }
    .alignItems(HorizontalAlign.Center)
    .width('100%')
    .backgroundColor($r('app.color.bg_card'))
    .borderRadius(16)
    .padding({ top: 32, bottom: 32, left: 20, right: 20 })
  }

  @Builder
  option(taskId: string, name: string) {
    Row({ space: 10 }) {
      Circle()
        .width(8)
        .height(8)
        .fill(this.linkCircleColor(taskId))
      Text(name)
        .fontSize(14)
        .fontColor(this.linkTextColor(taskId))
        .maxLines(1)
        .textOverflow({ overflow: TextOverflow.Ellipsis })
        .layoutWeight(1)
    }
    .width('100%')
    .height(40)
    .padding({ left: 10, right: 10 })
    .borderRadius(10)
    .backgroundColor(this.linkRowBackground(taskId))
    .id(this.linkRowId(taskId))
    .onClick(() => {
      if (this.store.timerState === TimerState.Idle) {
        this.store.linkedTaskId = taskId;
      }
    })
  }

  @Builder
  taskCard() {
    Column({ space: 8 }) {
      Text('关联任务')
        .fontSize(16)
        .fontWeight(FontWeight.Medium)
        .fontColor($r('app.color.text_primary'))
      this.option('', '自由专注')
      ForEach(this.openTasks(), (item: TaskItem) => {
        this.option(item.id, item.title)
      }, (item: TaskItem) => `${item.id}-${item.title}-${this.store.linkedTaskId === item.id}`)
    }
    .alignItems(HorizontalAlign.Start)
    .width('100%')
    .backgroundColor($r('app.color.bg_card'))
    .borderRadius(16)
    .padding(20)
  }

  @Builder
  recordCard() {
    Column({ space: 8 }) {
      Text('今日记录')
        .fontSize(16)
        .fontWeight(FontWeight.Medium)
        .fontColor($r('app.color.text_primary'))
      if (this.todayRecords().length === 0) {
        Text('还没有专注记录')
          .fontSize(13)
          .fontColor($r('app.color.text_secondary'))
      } else {
        ForEach(this.todayRecords(), (item: FocusRecord) => {
          Row() {
            Text(item.taskTitle)
              .fontSize(14)
              .fontColor($r('app.color.text_primary'))
              .layoutWeight(1)
              .maxLines(1)
              .textOverflow({ overflow: TextOverflow.Ellipsis })
            Text(`${this.timeText(item.finishedAt)} · ${item.minutes} 分钟`)
              .fontSize(12)
              .fontColor($r('app.color.text_secondary'))
          }
          .width('100%')
          .height(32)
        }, (item: FocusRecord) => item.id)
      }
    }
    .alignItems(HorizontalAlign.Start)
    .width('100%')
    .backgroundColor($r('app.color.bg_card'))
    .borderRadius(16)
    .padding(20)
  }
}
