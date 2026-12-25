import { AppStore } from '../model/AppStore';
import { DayValue, TaskItem, TaskStatus, STATUS_NAMES, TAG_NAMES } from '../model/Models';
import { addDays, focusMinutesOn, heatLevel, lastDays, startOfDay, streakDays } from '../model/TaskLogic';
import { BarChart } from '../components/BarChart';
import { StatCard } from '../components/StatCard';

interface ShareItem {
  label: string;
  amount: number;
  percent: number;
  shade: Resource;
}

@ComponentV2
export struct StatsView {
  @Param wide: boolean = true;
  @Local store: AppStore = AppStore.instance;
  @Local now: number = Date.now();
  @Local range: number = 7;

  days(): DayValue[] {
    const list: DayValue[] = lastDays(this.store.records, this.now, this.range);
    if (this.range === 14) {
      const result: DayValue[] = [];
      list.forEach((day: DayValue) => {
        const item: DayValue = {
          label: new Date(day.dayStart).getDate().toString(),
          dayStart: day.dayStart,
          value: day.value
        };
        result.push(item);
      });
      return result;
    }
    return list;
  }

  total(): number {
    let sum: number = 0;
    this.days().forEach((day: DayValue) => {
      sum += day.value;
    });
    return sum;
  }

  average(): number {
    return Math.round(this.total() / this.range);
  }

  best(): number {
    let max: number = 0;
    this.days().forEach((day: DayValue) => {
      if (day.value > max) {
        max = day.value;
      }
    });
    return max;
  }

  weeks(): DayValue[][] {
    const columns: DayValue[][] = [];
    const weekCount: number = 12;
    const start: number = addDays(startOfDay(this.now), -(11 * 7) - new Date(this.now).getDay());
    for (let week: number = 0; week < weekCount; week++) {
      const column: DayValue[] = [];
      for (let day: number = 0; day < 7; day++) {
        const dayStart: number = addDays(start, week * 7 + day);
        const value: number = dayStart > this.now ? -1 : focusMinutesOn(this.store.records, dayStart);
        const item: DayValue = { label: '', dayStart: dayStart, value: value };
        column.push(item);
      }
      columns.push(column);
    }
    return columns;
  }

  heatOpacity(level: number): number {
    const opacities: number[] = [0, 0.25, 0.45, 0.7, 1];
    if (level < 0 || level >= opacities.length) {
      return 0;
    }
    return opacities[level];
  }

  statusShares(): ShareItem[] {
    const shares: ShareItem[] = [];
    const shades: Resource[] = [
      $r('app.color.warning'),
      $r('app.color.brand'),
      $r('app.color.success')
    ];
    for (let status: number = 0; status < shades.length; status++) {
      const amount: number = this.countByStatus(status);
      const item: ShareItem = {
        label: STATUS_NAMES[status],
        amount: amount,
        percent: this.sharePercent(amount),
        shade: shades[status]
      };
      shares.push(item);
    }
    return shares;
  }

  tagShares(): ShareItem[] {
    const shares: ShareItem[] = [];
    for (let index: number = 0; index < TAG_NAMES.length; index++) {
      const amount: number = this.countByTag(TAG_NAMES[index]);
      const item: ShareItem = {
        label: TAG_NAMES[index],
        amount: amount,
        percent: this.sharePercent(amount),
        shade: $r('app.color.brand')
      };
      shares.push(item);
    }
    return shares;
  }

  private countByStatus(status: number): number {
    let count: number = 0;
    this.store.tasks.forEach((task: TaskItem) => {
      if (task.status === status as TaskStatus) {
        count++;
      }
    });
    return count;
  }

  private countByTag(tag: string): number {
    let count: number = 0;
    this.store.tasks.forEach((task: TaskItem) => {
      if (task.tag === tag) {
        count++;
      }
    });
    return count;
  }

  private sharePercent(amount: number): number {
    const total: number = this.store.tasks.length;
    if (total === 0) {
      return 0;
    }
    return Math.round(amount * 100 / total);
  }

  private goalHint(): string {
    return `高亮柱表示达到 ${this.store.dailyGoal} 分钟目标`;
  }

  private shareKey(item: ShareItem): string {
    return `${item.label}-${item.amount}-${item.percent}`;
  }

  private shareAmount(item: ShareItem): string {
    return `${item.amount} 项`;
  }

  private weekKey(week: DayValue[], weekIndex: number): string {
    return `${weekIndex}-${JSON.stringify(week)}`;
  }

  private isSelected(value: number): boolean {
    return this.range === value;
  }

  private selectRange(value: number): void {
    this.range = value;
  }

  @Builder
  rangeChip(label: string, chipId: string, value: number) {
    Text(label)
      .id(chipId)
      .fontSize(13)
      .height(32)
      .padding({ left: 14, right: 14 })
      .borderRadius(16)
      .textAlign(TextAlign.Center)
      .backgroundColor(this.isSelected(value) ? $r('app.color.brand') : $r('app.color.bg_card'))
      .fontColor(this.isSelected(value) ? $r('app.color.on_brand') : $r('app.color.text_primary'))
      .onClick(() => {
        this.selectRange(value);
      })
  }

  @Builder
  heatCard() {
    Column({ space: 16 }) {
      Text('近十二周热力图')
        .fontSize(16)
        .fontWeight(FontWeight.Medium)
        .fontColor($r('app.color.text_primary'))
      Row({ space: 4 }) {
        ForEach(this.weeks(), (week: DayValue[], weekIndex: number) => {
          Column({ space: 4 }) {
            ForEach(week, (day: DayValue) => {
              Stack() {
                Column()
                  .width('100%')
                  .height('100%')
                  .borderRadius(4)
                  .backgroundColor($r('app.color.bg_soft'))
                if (day.value > 0) {
                  Column()
                    .width('100%')
                    .height('100%')
                    .borderRadius(4)
                    .backgroundColor($r('app.color.brand'))
                    .opacity(this.heatOpacity(heatLevel(day.value)))
                }
              }
              .width('100%')
              .height(18)
              .opacity(day.value < 0 ? 0 : 1)
            }, (day: DayValue) => JSON.stringify(day))
          }
          .layoutWeight(1)
        }, (week: DayValue[], weekIndex: number) => this.weekKey(week, weekIndex))
      }
      .width('100%')
      Row({ space: 4 }) {
        Text('少')
          .fontSize(11)
          .fontColor($r('app.color.text_secondary'))
        Column()
          .width(12)
          .height(12)
          .borderRadius(3)
          .backgroundColor($r('app.color.bg_soft'))
        Column()
          .width(12)
          .height(12)
          .borderRadius(3)
          .backgroundColor($r('app.color.brand'))
          .opacity(this.heatOpacity(1))
        Column()
          .width(12)
          .height(12)
          .borderRadius(3)
          .backgroundColor($r('app.color.brand'))
          .opacity(this.heatOpacity(2))
        Column()
          .width(12)
          .height(12)
          .borderRadius(3)
          .backgroundColor($r('app.color.brand'))
          .opacity(this.heatOpacity(3))
        Column()
          .width(12)
          .height(12)
          .borderRadius(3)
          .backgroundColor($r('app.color.brand'))
          .opacity(this.heatOpacity(4))
        Text('多')
          .fontSize(11)
          .fontColor($r('app.color.text_secondary'))
      }
      .alignItems(VerticalAlign.Center)
    }
    .alignItems(HorizontalAlign.Start)
    .width('100%')
    .padding(20)
    .borderRadius(16)
    .backgroundColor($r('app.color.bg_card'))
  }

  @Builder
  shareRow(item: ShareItem) {
    Row({ space: 12 }) {
      Text(item.label)
        .fontSize(13)
        .fontColor($r('app.color.text_primary'))
        .width(52)
      Progress({ value: item.percent, total: 100, type: ProgressType.Linear })
        .layoutWeight(1)
        .color(item.shade)
        .backgroundColor($r('app.color.bg_soft'))
        .style({ strokeWidth: 8 })
      Text(this.shareAmount(item))
        .fontSize(12)
        .fontColor($r('app.color.text_secondary'))
        .width(40)
        .textAlign(TextAlign.End)
    }
    .width('100%')
    .height(24)
  }

  @Builder
  shareCard() {
    Column({ space: 12 }) {
      Text('任务分布')
        .fontSize(16)
        .fontWeight(FontWeight.Medium)
        .fontColor($r('app.color.text_primary'))
      ForEach(this.statusShares(), (item: ShareItem) => {
        this.shareRow(item)
      }, (item: ShareItem) => this.shareKey(item))
      Divider()
        .color($r('app.color.divider'))
      ForEach(this.tagShares(), (item: ShareItem) => {
        this.shareRow(item)
      }, (item: ShareItem) => this.shareKey(item))
    }
    .alignItems(HorizontalAlign.Start)
    .width('100%')
    .padding(20)
    .borderRadius(16)
    .backgroundColor($r('app.color.bg_card'))
  }

  build() {
    Scroll() {
      Column({ space: 16 }) {
        Row() {
          Text('专注统计')
            .fontSize(26)
            .fontWeight(FontWeight.Bold)
            .fontColor($r('app.color.text_primary'))
          Blank()
          Row({ space: 8 }) {
            this.rangeChip('近 7 天', 'range_7', 7)
            this.rangeChip('近 14 天', 'range_14', 14)
          }
        }
        .width('100%')

        GridRow({ columns: this.wide ? 4 : 2, gutter: 16 }) {
          GridCol({ span: 1 }) {
            StatCard({ caption: '累计时长', amount: this.total().toString(), unit: '分钟', accent: $r('app.color.brand') })
          }
          GridCol({ span: 1 }) {
            StatCard({ caption: '日均时长', amount: this.average().toString(), unit: '分钟', accent: $r('app.color.success') })
          }
          GridCol({ span: 1 }) {
            StatCard({ caption: '单日最佳', amount: this.best().toString(), unit: '分钟', accent: $r('app.color.warning') })
          }
          GridCol({ span: 1 }) {
            StatCard({ caption: '连续专注', amount: streakDays(this.store.records, this.now).toString(), unit: '天', accent: $r('app.color.danger') })
          }
        }
        .width('100%')

        Column({ space: 16 }) {
          Text('每日专注时长')
            .fontSize(16)
            .fontWeight(FontWeight.Medium)
            .fontColor($r('app.color.text_primary'))
          BarChart({ days: this.days(), goal: this.store.dailyGoal, chartHeight: 180 })
          Text(this.goalHint())
            .fontSize(12)
            .fontColor($r('app.color.text_secondary'))
        }
        .alignItems(HorizontalAlign.Start)
        .width('100%')
        .padding(20)
        .borderRadius(16)
        .backgroundColor($r('app.color.bg_card'))

        if (this.wide) {
          Row({ space: 16 }) {
            Column() {
              this.heatCard()
            }
            .layoutWeight(1)
            Column() {
              this.shareCard()
            }
            .layoutWeight(1)
          }
          .width('100%')
          .alignItems(VerticalAlign.Top)
        } else {
          this.heatCard()
          this.shareCard()
        }
      }
      .alignItems(HorizontalAlign.Start)
      .width('100%')
      .padding(24)
    }
    .width('100%')
    .height('100%')
    .align(Alignment.Top)
    .scrollBar(BarState.Off)
    .backgroundColor($r('app.color.bg_page'))
  }
}
