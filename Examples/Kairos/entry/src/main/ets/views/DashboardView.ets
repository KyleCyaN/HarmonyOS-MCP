import { AppStore } from '../model/AppStore';
import { priorityColor, STATUS_NAMES, TaskItem, TaskStatus } from '../model/Models';
import { completedOn, completionRate, filterTasks, focusMinutesOn, lastDays, streakDays } from '../model/TaskLogic';
import { StatCard } from '../components/StatCard';
import { BarChart } from '../components/BarChart';

@ComponentV2
export struct DashboardView {
  @Param wide: boolean = true;
  @Event onNavigate: (page: number) => void = () => {};
  @Local store: AppStore = AppStore.instance;
  @Local now: number = Date.now();

  aboutToAppear(): void {
    this.now = Date.now();
  }

  greeting(): string {
    const hour = new Date(this.now).getHours();
    if (hour < 6) {
      return '夜深了';
    }
    if (hour < 12) {
      return '早上好';
    }
    if (hour < 14) {
      return '中午好';
    }
    if (hour < 18) {
      return '下午好';
    }
    return '晚上好';
  }

  dateText(): string {
    const d = new Date(this.now);
    return `${d.getMonth() + 1}月${d.getDate()}日 星期${'日一二三四五六'.charAt(d.getDay())}`;
  }

  todayMinutes(): number {
    return focusMinutesOn(this.store.records, this.now);
  }

  goalPercent(): number {
    const goal = this.store.dailyGoal;
    return goal <= 0 ? 0 : Math.min(100, Math.round(this.todayMinutes() * 100 / goal));
  }

  openCount(): number {
    let count = 0;
    this.store.tasks.forEach((task: TaskItem) => {
      if (task.status !== TaskStatus.Done) {
        count++;
      }
    });
    return count;
  }

  doingCount(): number {
    let count = 0;
    this.store.tasks.forEach((task: TaskItem) => {
      if (task.status === TaskStatus.Doing) {
        count++;
      }
    });
    return count;
  }

  nextTasks(): TaskItem[] {
    const doing = filterTasks(this.store.tasks, TaskStatus.Doing, '', -1);
    const todo = filterTasks(this.store.tasks, TaskStatus.Todo, '', -1);
    return doing.concat(todo).slice(0, 5);
  }

  @Builder
  goalCard() {
    Column({ space: 16 }) {
      Text('今日目标')
        .fontSize(16)
        .fontWeight(FontWeight.Medium)
        .fontColor($r('app.color.text_primary'))
        .width('100%')
      Stack() {
        Progress({ value: this.goalPercent(), total: 100, type: ProgressType.Ring })
          .width(148)
          .height(148)
          .color($r('app.color.brand'))
          .backgroundColor($r('app.color.bg_soft'))
          .style({ strokeWidth: 14 })
        Column() {
          Text(`${this.goalPercent()}%`)
            .fontSize(28)
            .fontWeight(FontWeight.Bold)
            .fontColor($r('app.color.text_primary'))
            .id('goal_percent')
          Text(`${this.todayMinutes()} / ${this.store.dailyGoal} 分钟`)
            .fontSize(12)
            .fontColor($r('app.color.text_secondary'))
        }
      }
      Button('开始专注')
        .id('dashboard_focus')
        .width('100%')
        .height(40)
        .backgroundColor($r('app.color.brand'))
        .fontColor($r('app.color.on_brand'))
        .onClick(() => {
          this.onNavigate(2);
        })
    }
    .width('100%')
    .alignItems(HorizontalAlign.Center)
    .backgroundColor($r('app.color.bg_card'))
    .borderRadius(16)
    .padding(20)
  }

  @Builder
  weekCard() {
    Column({ space: 16 }) {
      Text('近七天专注')
        .fontSize(16)
        .fontWeight(FontWeight.Medium)
        .fontColor($r('app.color.text_primary'))
      BarChart({ days: lastDays(this.store.records, this.now, 7), goal: this.store.dailyGoal, chartHeight: 200 })
    }
    .alignItems(HorizontalAlign.Start)
    .width('100%')
    .backgroundColor($r('app.color.bg_card'))
    .borderRadius(16)
    .padding(20)
  }

  build() {
    Scroll() {
      Column({ space: 16 }) {
        Column({ space: 4 }) {
          Text(`${this.greeting()}，今天也要专注`)
            .fontSize(26)
            .fontWeight(FontWeight.Bold)
            .fontColor($r('app.color.text_primary'))
            .id('dashboard_title')
          Text(this.dateText())
            .fontSize(13)
            .fontColor($r('app.color.text_secondary'))
        }
        .alignItems(HorizontalAlign.Start)

        GridRow({ columns: this.wide ? 4 : 2, gutter: 16 }) {
          GridCol({ span: 1 }) {
            StatCard({
              caption: '今日完成',
              amount: completedOn(this.store.tasks, this.now).toString(),
              unit: '项',
              hint: `累计完成率 ${completionRate(this.store.tasks)}%`,
              accent: $r('app.color.success')
            })
          }

          GridCol({ span: 1 }) {
            StatCard({
              caption: '待处理',
              amount: this.openCount().toString(),
              unit: '项',
              hint: `${this.doingCount()} 项进行中`,
              accent: $r('app.color.warning')
            })
          }

          GridCol({ span: 1 }) {
            StatCard({
              caption: '今日专注',
              amount: this.todayMinutes().toString(),
              unit: '分钟',
              hint: `目标 ${this.store.dailyGoal} 分钟`,
              accent: $r('app.color.brand')
            })
          }

          GridCol({ span: 1 }) {
            StatCard({
              caption: '连续专注',
              amount: streakDays(this.store.records, this.now).toString(),
              unit: '天',
              hint: '保持节奏',
              accent: $r('app.color.danger')
            })
          }
        }
        .width('100%')

        if (this.wide) {
          Row({ space: 16 }) {
            Column() {
              this.goalCard()
            }
            .width(280)

            Column() {
              this.weekCard()
            }
            .layoutWeight(1)
          }
          .width('100%')
          .alignItems(VerticalAlign.Top)
        } else {
          Column() {
            this.goalCard()
          }
          .width('100%')

          Column() {
            this.weekCard()
          }
          .width('100%')
        }

        Column({ space: 4 }) {
          Row() {
            Text('接下来')
              .fontSize(16)
              .fontWeight(FontWeight.Medium)
              .fontColor($r('app.color.text_primary'))
            Blank()
            Text('查看看板')
              .fontSize(13)
              .fontColor($r('app.color.brand'))
              .id('dashboard_board')
              .onClick(() => {
                this.onNavigate(1);
              })
          }
          .width('100%')

          if (this.nextTasks().length === 0) {
            Text('没有待处理的任务')
              .fontSize(13)
              .fontColor($r('app.color.text_secondary'))
              .padding({ top: 16, bottom: 16 })
          } else {
            ForEach(this.nextTasks(), (task: TaskItem) => {
              Row({ space: 12 }) {
                Circle()
                  .width(10)
                  .height(10)
                  .fill(priorityColor(task.priority))
                Column({ space: 2 }) {
                  Text(task.title)
                    .fontSize(15)
                    .fontColor($r('app.color.text_primary'))
                    .maxLines(1)
                    .textOverflow({ overflow: TextOverflow.Ellipsis })
                  Text(`${task.tag} · ${STATUS_NAMES[task.status]}`)
                    .fontSize(12)
                    .fontColor($r('app.color.text_secondary'))
                }
                .alignItems(HorizontalAlign.Start)
                .layoutWeight(1)

                Button('完成')
                  .height(30)
                  .fontSize(13)
                  .backgroundColor($r('app.color.brand_soft'))
                  .fontColor($r('app.color.brand'))
                  .id(`finish_${task.id}`)
                  .onClick(() => {
                    this.store.moveTask(task.id, TaskStatus.Done);
                  })
              }
              .width('100%')
              .height(52)
            }, (task: TaskItem) => JSON.stringify(task))
          }
        }
        .alignItems(HorizontalAlign.Start)
        .width('100%')
        .backgroundColor($r('app.color.bg_card'))
        .borderRadius(16)
        .padding(20)
      }
      .width('100%')
      .padding(24)
      .alignItems(HorizontalAlign.Start)
    }
    .width('100%')
    .height('100%')
    .align(Alignment.Top)
    .scrollBar(BarState.Off)
    .edgeEffect(EdgeEffect.Spring)
  }
}
