import { DayValue } from '../model/Models';

@ComponentV2
export struct BarChart {
  @Require @Param days: DayValue[];
  @Param goal: number = 0;
  @Param chartHeight: number = 160;

  top(): number {
    let maxValue: number = Math.max(1, this.goal);
    for (const day of this.days) {
      if (day.value > maxValue) {
        maxValue = day.value;
      }
    }
    return maxValue;
  }

  barHeight(value: number): number {
    if (value <= 0) {
      return 4;
    }
    return Math.max(8, value / this.top() * (this.chartHeight - 28));
  }

  barColor(value: number): ResourceColor {
    if (value <= 0) {
      return $r('app.color.bg_soft');
    }
    return $r('app.color.brand');
  }

  barOpacity(value: number): number {
    if (value <= 0 || (this.goal > 0 && value >= this.goal)) {
      return 1;
    }
    return 0.55;
  }

  private label(day: DayValue): ResourceStr {
    if (day.label === 'today') {
      return $r('app.string.core_today');
    }
    if (day.label === new Date(day.dayStart).getDate().toString()) {
      return day.label;
    }
    const names: Resource[] = [
      $r('app.string.core_sun'), $r('app.string.core_mon'), $r('app.string.core_tue'), $r('app.string.core_wed'),
      $r('app.string.core_thu'), $r('app.string.core_fri'), $r('app.string.core_sat')
    ];
    return names[new Date(day.dayStart).getDay()];
  }

  build() {
    Column({ space: 8 }) {
      Row() {
        ForEach(this.days, (day: DayValue) => {
          Column({ space: 6 }) {
            Text(`${day.value}`)
              .fontSize(11)
              .fontColor($r('app.color.text_secondary'))
            Column()
              .width(24)
              .height(this.barHeight(day.value))
              .borderRadius(6)
              .backgroundColor(this.barColor(day.value))
              .opacity(this.barOpacity(day.value))
          }
          .layoutWeight(1)
          .height('100%')
          .justifyContent(FlexAlign.End)
        }, (day: DayValue) => JSON.stringify(day))
      }
      .width('100%')
      .height(this.chartHeight)
      .alignItems(VerticalAlign.Bottom)

      Row() {
        ForEach(this.days, (day: DayValue) => {
          Text(this.label(day))
            .layoutWeight(1)
            .textAlign(TextAlign.Center)
            .fontSize(12)
            .fontColor($r('app.color.text_secondary'))
        }, (day: DayValue) => JSON.stringify(day))
      }
      .width('100%')
    }
    .width('100%')
  }
}
