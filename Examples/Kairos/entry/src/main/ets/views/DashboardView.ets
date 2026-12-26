import { AppStore } from '../model/AppStore';
import { priorityColor, TaskItem, TaskStatus } from '../model/Models';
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

  greeting(): Resource {
    const hour = new Date(this.now).getHours();
    if (hour < 6) {
      return $r('app.string.dashboard_night');
    }
    if (hour < 12) {
      return $r('app.string.dashboard_morning');
    }
    if (hour < 14) {
      return $r('app.string.dashboard_noon');
    }
    if (hour < 18) {
      return $r('app.string.dashboard_afternoon');
    }
    return $r('app.string.dashboard_evening');
  }

  dateText(): string {
    const locale = this.store.tr($r('app.string.dashboard_date_locale'));
    return new Date(this.now).toLocaleDateString(locale || undefined, { month: 'long', day: 'numeric', weekday: 'long' });
  }

  todayMinutes(): number {
    return focusMinutesOn(this.store.records, this.now);
  }

  goalPercent(): number {
    const goal = this.store.dailyGoal;
    return goal <= 0 ? 0 : Math.min(100, Math.round(this.todayMinutes() * 100 / goal));
  }

  @Computed
  get streak(): number {
    return streakDays(this.store.records, this.now);
  }

  @Computed
  get completedToday(): number {
    return completedOn(this.store.tasks, this.now);
  }

  @Computed
  get openCount(): number {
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
      Text($r('app.string.dashboard_goal'))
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
          Text($r('app.string.dashboard_goal_progress', this.todayMinutes(), this.store.dailyGoal))
            .fontSize(12)
            .fontColor($r('app.color.text_secondary'))
        }
      }
      Button($r('app.string.dashboard_start'))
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
      Text($r('app.string.dashboard_week'))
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
          Text(this.greeting())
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
              caption: $r('app.string.dashboard_completed'),
              amount: this.completedToday.toString(),
              unit: this.completedToday === 1 ? $r('app.string.dashboard_task') :
                $r('app.string.dashboard_tasks'),
              hint: $r('app.string.dashboard_rate', `${completionRate(this.store.tasks)}%`),
              accent: $r('app.color.success')
            })
          }

          GridCol({ span: 1 }) {
            StatCard({
              caption: $r('app.string.dashboard_pending'),
              amount: this.openCount.toString(),
              unit: this.openCount === 1 ? $r('app.string.dashboard_task') : $r('app.string.dashboard_tasks'),
              hint: $r('app.string.dashboard_doing', this.doingCount()),
              accent: $r('app.color.warning')
            })
          }

          GridCol({ span: 1 }) {
            StatCard({
              caption: $r('app.string.dashboard_focus'),
              amount: this.todayMinutes().toString(),
              unit: $r('app.string.stats_minutes'),
              hint: $r('app.string.dashboard_goal_hint', this.store.dailyGoal),
              accent: $r('app.color.brand')
            })
          }

          GridCol({ span: 1 }) {
            StatCard({
              caption: $r('app.string.stats_streak'),
              amount: this.streak.toString(),
              unit: this.streak === 1 ? $r('app.string.stats_day') :
                $r('app.string.stats_days'),
              hint: $r('app.string.dashboard_keep_going'),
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
            Text($r('app.string.dashboard_next'))
              .fontSize(16)
              .fontWeight(FontWeight.Medium)
              .fontColor($r('app.color.text_primary'))
            Blank()
            Text($r('app.string.dashboard_board'))
              .fontSize(13)
              .fontColor($r('app.color.brand'))
              .id('dashboard_board')
              .onClick(() => {
                this.onNavigate(1);
              })
          }
          .width('100%')

          if (this.nextTasks().length === 0) {
            Text($r('app.string.dashboard_no_tasks'))
              .fontSize(13)
              .fontColor($r('app.color.text_secondary'))
              .padding({ top: 16, bottom: 16 })
          } else {
            ForEach(this.nextTasks(), (task: TaskItem) => {
              Row({ space: 12 }) {
                Row() {}
                  .width(10)
                  .height(10)
                  .borderRadius(5)
                  .backgroundColor(priorityColor(task.priority))
                Column({ space: 2 }) {
                  Text(task.title)
                    .fontSize(15)
                    .fontColor($r('app.color.text_primary'))
                    .maxLines(1)
                    .textOverflow({ overflow: TextOverflow.Ellipsis })
                  Text($r('app.string.dashboard_tag_status', this.store.tagName(task.tag),
                    this.store.statusName(task.status)))
                    .fontSize(12)
                    .fontColor($r('app.color.text_secondary'))
                }
                .alignItems(HorizontalAlign.Start)
                .layoutWeight(1)

                Button($r('app.string.core_complete'))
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
