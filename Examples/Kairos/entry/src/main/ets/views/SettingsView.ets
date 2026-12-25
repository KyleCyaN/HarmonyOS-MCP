import { AppStore } from '../model/AppStore';
import { ThemeMode } from '../model/Models';

const THEME_NAMES: string[] = ['跟随系统', '浅色', '深色'];

@ComponentV2
export struct SettingsView {
  @Local store: AppStore = AppStore.instance;

  private themeKey(name: string, index: number): string {
    return `${name}-${this.store.themeMode === index}`;
  }

  private isThemeSelected(index: number): boolean {
    return this.store.themeMode === index;
  }

  private chooseTheme(index: number): void {
    this.store.setThemeMode(index as ThemeMode);
  }

  private goalLabel(): string {
    return `${this.store.dailyGoal} 分钟`;
  }

  private summaryText(): string {
    return `${this.store.tasks.length} 项任务，${this.store.records.length} 条专注记录，仅保存在本机`;
  }

  private decreaseGoal(): void {
    this.store.setDailyGoal(Math.max(15, this.store.dailyGoal - 15));
  }

  private increaseGoal(): void {
    this.store.setDailyGoal(Math.min(240, this.store.dailyGoal + 15));
  }

  private confirm(message: string, action: () => void): void {
    this.getUIContext().showAlertDialog({
      title: '请确认',
      message: message,
      autoCancel: true,
      primaryButton: {
        value: '取消',
        action: () => {
        }
      },
      secondaryButton: {
        value: '确定',
        fontColor: $r('app.color.danger'),
        action: action
      }
    });
  }

  private askRestore(): void {
    this.confirm('现有的任务和记录会被示例数据替换。', () => {
      this.store.restoreSamples();
    });
  }

  private askClear(): void {
    this.confirm('所有任务和专注记录都会被删除，无法恢复。', () => {
      this.store.clearAll();
    });
  }

  private onSliderChange(value: number, mode: SliderChangeMode): void {
    if (mode === SliderChangeMode.End || mode === SliderChangeMode.Click) {
      this.store.setDailyGoal(Math.round(value));
    }
  }

  @Builder
  themeChip(name: string, index: number) {
    Text(name)
      .id(`theme_${index}`)
      .fontSize(13)
      .height(32)
      .padding({ left: 14, right: 14 })
      .borderRadius(16)
      .textAlign(TextAlign.Center)
      .backgroundColor(this.isThemeSelected(index) ? $r('app.color.brand') : $r('app.color.bg_soft'))
      .fontColor(this.isThemeSelected(index) ? $r('app.color.on_brand') : $r('app.color.text_primary'))
      .onClick(() => {
        this.chooseTheme(index);
      })
  }

  build() {
    Scroll() {
      Column({ space: 16 }) {
        Text('设置')
          .fontSize(26)
          .fontWeight(FontWeight.Bold)
          .fontColor($r('app.color.text_primary'))

        Column({ space: 12 }) {
          Text('外观')
            .fontSize(16)
            .fontWeight(FontWeight.Medium)
            .fontColor($r('app.color.text_primary'))
          Row({ space: 8 }) {
            ForEach(THEME_NAMES, (name: string, index: number) => {
              this.themeChip(name, index)
            }, (name: string, index: number) => this.themeKey(name, index))
          }
        }
        .alignItems(HorizontalAlign.Start)
        .width('100%')
        .padding(20)
        .borderRadius(16)
        .backgroundColor($r('app.color.bg_card'))

        Column({ space: 12 }) {
          Row() {
            Text('每日专注目标')
              .fontSize(16)
              .fontWeight(FontWeight.Medium)
              .fontColor($r('app.color.text_primary'))
            Blank()
            Text(this.goalLabel())
              .id('goal_text')
              .fontSize(15)
              .fontWeight(FontWeight.Medium)
              .fontColor($r('app.color.brand'))
          }
          .width('100%')
          Row({ space: 12 }) {
            Button('−')
              .id('goal_minus')
              .type(ButtonType.Circle)
              .width(36)
              .height(36)
              .fontSize(18)
              .backgroundColor($r('app.color.bg_soft'))
              .fontColor($r('app.color.text_primary'))
              .onClick(() => {
                this.decreaseGoal();
              })
            Slider({ value: this.store.dailyGoal, min: 15, max: 240, step: 15 })
              .id('goal_slider')
              .layoutWeight(1)
              .selectedColor($r('app.color.brand'))
              .onChange((value: number, mode: SliderChangeMode) => {
                this.onSliderChange(value, mode);
              })
            Button('+')
              .id('goal_plus')
              .type(ButtonType.Circle)
              .width(36)
              .height(36)
              .fontSize(18)
              .backgroundColor($r('app.color.bg_soft'))
              .fontColor($r('app.color.text_primary'))
              .onClick(() => {
                this.increaseGoal();
              })
          }
          .width('100%')
        }
        .alignItems(HorizontalAlign.Start)
        .width('100%')
        .padding(20)
        .borderRadius(16)
        .backgroundColor($r('app.color.bg_card'))

        Column({ space: 12 }) {
          Text('数据')
            .fontSize(16)
            .fontWeight(FontWeight.Medium)
            .fontColor($r('app.color.text_primary'))
          Text(this.summaryText())
            .id('data_summary')
            .fontSize(13)
            .fontColor($r('app.color.text_secondary'))
          Row({ space: 12 }) {
            Button('恢复示例数据')
              .id('restore_samples')
              .height(38)
              .backgroundColor($r('app.color.bg_soft'))
              .fontColor($r('app.color.text_primary'))
              .onClick(() => {
                this.askRestore();
              })
            Button('清空全部数据')
              .id('clear_data')
              .height(38)
              .backgroundColor($r('app.color.bg_soft'))
              .fontColor($r('app.color.danger'))
              .onClick(() => {
                this.askClear();
              })
          }
        }
        .alignItems(HorizontalAlign.Start)
        .width('100%')
        .padding(20)
        .borderRadius(16)
        .backgroundColor($r('app.color.bg_card'))

        Column({ space: 12 }) {
          Text('关于')
            .fontSize(16)
            .fontWeight(FontWeight.Medium)
            .fontColor($r('app.color.text_primary'))
          Text('Kairos 1.0.0 · 使用 ArkTS 与 ArkUI 构建')
            .fontSize(13)
            .fontColor($r('app.color.text_secondary'))
          Text('Kairos 是古希腊语中「恰当的时刻」')
            .fontSize(13)
            .fontColor($r('app.color.text_secondary'))
        }
        .alignItems(HorizontalAlign.Start)
        .width('100%')
        .padding(20)
        .borderRadius(16)
        .backgroundColor($r('app.color.bg_card'))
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
