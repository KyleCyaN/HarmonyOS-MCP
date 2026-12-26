import { LengthMetrics } from '@kit.ArkUI';
import { AppStore } from '../model/AppStore';
import { TimerState } from '../model/Models';
import { formatClock } from '../model/TaskLogic';
import { DashboardView } from '../views/DashboardView';
import { BoardView } from '../views/BoardView';
import { FocusView } from '../views/FocusView';
import { StatsView } from '../views/StatsView';
import { SettingsView } from '../views/SettingsView';

interface NavItem {
  label: Resource;
  symbol: Resource;
}

const NAV_ITEMS: NavItem[] = [
  { label: $r('app.string.core_nav_dashboard'), symbol: $r('sys.symbol.house') },
  { label: $r('app.string.core_nav_board'), symbol: $r('sys.symbol.list_square_bill') },
  { label: $r('app.string.core_nav_focus'), symbol: $r('sys.symbol.timer') },
  { label: $r('app.string.core_nav_stats'), symbol: $r('sys.symbol.histogram') },
  { label: $r('app.string.core_nav_settings'), symbol: $r('sys.symbol.gearshape') }
];

@Entry
@ComponentV2
struct Index {
  @Local store: AppStore = AppStore.instance;
  @Local current: number = 0;
  @Local pageWidth: number = 1000;

  isWide(): boolean {
    return this.pageWidth >= 720;
  }

  navBackground(index: number): ResourceColor {
    return this.current === index ? $r('app.color.brand_soft') : Color.Transparent;
  }

  navIconColor(index: number): ResourceColor {
    return this.current === index ? $r('app.color.brand') : $r('app.color.text_secondary');
  }

  navLabelColor(index: number): ResourceColor {
    return this.current === index ? $r('app.color.brand') : $r('app.color.text_primary');
  }

  miniTimerLabel(): Resource {
    return this.store.timerState === TimerState.Paused ?
      $r('app.string.core_focus_paused') : $r('app.string.core_focus_running');
  }

  @Builder
  sidebar() {
    Column({ space: 6 }) {
      Row({ space: 10 }) {
        Text($r('app.string.core_initial'))
          .fontSize(18)
          .fontWeight(FontWeight.Bold)
          .fontColor($r('app.color.on_brand'))
          .width(36)
          .height(36)
          .textAlign(TextAlign.Center)
          .borderRadius(10)
          .backgroundColor($r('app.color.brand'))
        Column({ space: 2 }) {
          Text($r('app.string.ability_label'))
            .fontSize(18)
            .fontWeight(FontWeight.Bold)
            .fontColor($r('app.color.text_primary'))
          Text($r('app.string.core_subtitle'))
            .fontSize(11)
            .fontColor($r('app.color.text_secondary'))
        }
        .alignItems(HorizontalAlign.Start)
      }
      .width('100%')
      .margin({ bottom: 20 })

      ForEach(NAV_ITEMS, (item: NavItem, index: number) => {
        this.navRow(item, index)
      }, (item: NavItem, index: number) => `${index}-${this.current === index}`)

      Blank()

      if (this.store.timerState !== TimerState.Idle) {
        Row() {
          Text(this.miniTimerLabel())
            .fontSize(13)
            .fontColor($r('app.color.brand'))
          Blank()
          Text(formatClock(this.store.remainingSeconds))
            .fontSize(15)
            .fontWeight(FontWeight.Bold)
            .fontColor($r('app.color.brand'))
        }
        .id('mini_timer')
        .width('100%')
        .padding(12)
        .borderRadius(12)
        .backgroundColor($r('app.color.brand_soft'))
        .onClick(() => {
          this.current = 2;
        })
      }
    }
    .width(208)
    .height('100%')
    .backgroundColor($r('app.color.bg_sidebar'))
    .padding(16)
  }

  @Builder
  navRow(item: NavItem, index: number) {
    Row({ space: 12 }) {
      SymbolGlyph(item.symbol)
        .fontSize(20)
        .fontColor([this.navIconColor(index)])
      Text(item.label)
        .fontSize(15)
        .fontWeight(this.current === index ? FontWeight.Medium : FontWeight.Regular)
        .fontColor(this.navLabelColor(index))
    }
    .width('100%')
    .height(44)
    .padding({ start: LengthMetrics.vp(12), end: LengthMetrics.vp(12) })
    .borderRadius(12)
    .backgroundColor(this.navBackground(index))
    .id(`nav_${index}`)
    .onClick(() => {
      this.current = index;
    })
  }

  @Builder
  bottomItem(item: NavItem, index: number) {
    Column({ space: 2 }) {
      SymbolGlyph(item.symbol)
        .fontSize(22)
        .fontColor([this.navIconColor(index)])
      Text(item.label)
        .fontSize(11)
        .fontColor(this.navLabelColor(index))
    }
    .layoutWeight(1)
    .height('100%')
    .justifyContent(FlexAlign.Center)
    .id(`nav_${index}`)
    .onClick(() => {
      this.current = index;
    })
  }

  @Builder
  bottomBar() {
    Row() {
      ForEach(NAV_ITEMS, (item: NavItem, index: number) => {
        this.bottomItem(item, index)
      }, (item: NavItem, index: number) => `${index}-${this.current === index}`)
    }
    .width('100%')
    .height(60)
    .backgroundColor($r('app.color.bg_sidebar'))
  }

  @Builder
  content() {
    if (this.current === 0) {
      DashboardView({
        wide: this.isWide(),
        onNavigate: (page: number) => {
          this.current = page;
        }
      })
    } else if (this.current === 1) {
      BoardView({ wide: this.isWide() })
    } else if (this.current === 2) {
      FocusView({ wide: this.isWide() })
    } else if (this.current === 3) {
      StatsView({ wide: this.isWide() })
    } else {
      SettingsView()
    }
  }

  build() {
    Column() {
      if (this.store.saveFailed) {
        Row({ space: 12 }) {
          Text($r('app.string.core_save_failed'))
            .layoutWeight(1)
            .fontSize(14)
            .fontColor($r('app.color.text_primary'))
          Button($r('app.string.core_retry_save'))
            .id('retry_save')
            .onClick(() => this.store.retrySave())
        }
        .id('save_failed')
        .width('100%')
        .padding(12)
        .backgroundColor($r('app.color.brand_soft'))
      }
      if (this.store.loadFailed) {
        Column({ space: 16 }) {
          Text($r('app.string.core_load_failed'))
            .fontColor($r('app.color.text_primary'))
          Button($r('app.string.core_retry'))
            .id('retry_load')
            .onClick(() => this.store.retryLoad())
        }
        .padding(24)
        .justifyContent(FlexAlign.Center)
        .height('100%')
      } else if (this.isWide()) {
        Row() {
          this.sidebar()
          Column() {
            this.content()
          }
          .layoutWeight(1)
          .height('100%')
        }
        .width('100%')
        .layoutWeight(1)
      } else {
        Column() {
          Column() {
            this.content()
          }
          .layoutWeight(1)
          .width('100%')

          this.bottomBar()
        }
        .width('100%')
        .layoutWeight(1)
      }
    }
    .width('100%')
    .height('100%')
    .backgroundColor($r('app.color.bg_page'))
    .onAreaChange((oldArea: Area, newArea: Area) => {
      this.pageWidth = Number(newArea.width);
    })
  }
}
