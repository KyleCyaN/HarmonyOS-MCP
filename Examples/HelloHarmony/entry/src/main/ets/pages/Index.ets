import { Counter } from '../model/Counter';

@Entry
@Component
struct Index {
  @State count: number = 0;
  private counter: Counter = new Counter(10);

  build() {
    Column({ space: 16 }) {
      Text($r('app.string.title'))
        .id('title')
        .fontSize(32)
      Text($r('app.string.count', this.count))
        .id('count')
        .fontSize(20)
      Row({ space: 12 }) {
        Button($r('app.string.add'))
          .id('add')
          .onClick(() => {
            this.counter.add();
            this.count = this.counter.value;
          })
        Button($r('app.string.reset'))
          .id('reset')
          .onClick(() => {
            this.counter.reset();
            this.count = this.counter.value;
          })
      }
    }
    .width('100%')
    .height('100%')
    .justifyContent(FlexAlign.Center)
  }
}
