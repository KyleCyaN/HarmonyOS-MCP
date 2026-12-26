import { LengthMetrics } from '@kit.ArkUI';
import { AppStore } from '../model/AppStore';
import { ThemeMode } from '../model/Models';

const THEME_NAMES: Resource[] = [
  $r('app.string.settings_system'),
  $r('app.string.settings_light'),
  $r('app.string.settings_dark')
];

@ComponentV2
export struct SettingsView {
  @Local store: AppStore = AppStore.instance;

  private themeKey(index: number): string {
    return `${index}-${this.store.themeMode === index}`;
  }

  private isThemeSelected(index: number): boolean {
    return this.store.themeMode === index;
  }

  private chooseTheme(index: number): void {
    this.store.setThemeMode(index as ThemeMode);
  }

  private decreaseGoal(): void {
    this.store.setDailyGoal(Math.max(15, this.store.dailyGoal - 15));
  }

  private increaseGoal(): void {
    this.store.setDailyGoal(Math.min(240, this.store.dailyGoal + 15));
  }

  private confirm(message: Resource, action: () => void): void {
    this.getUIContext().showAlertDialog({
      title: $r('app.string.settings_confirm_title'),
      message: message,
      autoCancel: true,
      primaryButton: {
        value: $r('app.string.core_cancel'),
        action: () => {
        }
      },
      secondaryButton: {
        value: $r('app.string.settings_confirm'),
        fontColor: $r('app.color.danger'),
        action: action
      }
    });
  }

  private askRestore(): void {
    this.confirm($r('app.string.settings_restore_message'), () => {
      this.store.restoreSamples();
    });
  }

  private askClear(): void {
    this.confirm($r('app.string.settings_clear_message'), () => {
      this.store.clearAll();
    });
  }

  private onSliderChange(value: number, mode: SliderChangeMode): void {
    if (mode === SliderChangeMode.End || mode === SliderChangeMode.Click) {
      this.store.setDailyGoal(Math.round(value));
    }
  }

  @Builder
  themeChip(name: Resource, index: number) {
    Text(name)
      .id(`theme_${index}`)
      .fontSize(13)
      .height(32)
      .padding({ start: LengthMetrics.vp(14), end: LengthMetrics.vp(14) })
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
        Text($r('app.string.core_nav_settings'))
          .fontSize(26)
          .fontWeight(FontWeight.Bold)
          .fontColor($r('app.color.text_primary'))

        Column({ space: 12 }) {
          Text($r('app.string.settings_appearance'))
            .fontSize(16)
            .fontWeight(FontWeight.Medium)
            .fontColor($r('app.color.text_primary'))
          Row({ space: 8 }) {
            ForEach(THEME_NAMES, (name: Resource, index: number) => {
              this.themeChip(name, index)
            }, (_name: Resource, index: number) => this.themeKey(index))
          }
        }
        .alignItems(HorizontalAlign.Start)
        .width('100%')
        .padding(20)
        .borderRadius(16)
        .backgroundColor($r('app.color.bg_card'))

        Column({ space: 12 }) {
          Row() {
            Text($r('app.string.settings_daily_goal'))
              .fontSize(16)
              .fontWeight(FontWeight.Medium)
              .fontColor($r('app.color.text_primary'))
            Blank()
            Text($r('app.string.settings_goal_minutes', this.store.dailyGoal))
              .id('goal_text')
              .fontSize(15)
              .fontWeight(FontWeight.Medium)
              .fontColor($r('app.color.brand'))
          }
          .width('100%')
          Row({ space: 12 }) {
            Button($r('app.string.settings_minus'))
              .accessibilityText($r('app.string.settings_goal_decrease'))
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
            Button($r('app.string.settings_plus'))
              .accessibilityText($r('app.string.settings_goal_increase'))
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
          Text($r('app.string.settings_data'))
            .fontSize(16)
            .fontWeight(FontWeight.Medium)
            .fontColor($r('app.color.text_primary'))
          Text($r('app.string.settings_summary', this.store.tasks.length, this.store.records.length))
            .id('data_summary')
            .fontSize(13)
            .fontColor($r('app.color.text_secondary'))
          Row({ space: 12 }) {
            Button($r('app.string.settings_restore'))
              .id('restore_samples')
              .height(38)
              .backgroundColor($r('app.color.bg_soft'))
              .fontColor($r('app.color.text_primary'))
              .onClick(() => {
                this.askRestore();
              })
            Button($r('app.string.settings_clear'))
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
          Text($r('app.string.settings_about'))
            .fontSize(16)
            .fontWeight(FontWeight.Medium)
            .fontColor($r('app.color.text_primary'))
          Text($r('app.string.settings_version'))
            .fontSize(13)
            .fontColor($r('app.color.text_secondary'))
          Text($r('app.string.settings_meaning'))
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
