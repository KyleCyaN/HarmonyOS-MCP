import { LengthMetrics } from '@kit.ArkUI';
import { AppStore } from '../model/AppStore';
import { Priority, STATUS_NAMES, TaskItem, TaskStatus } from '../model/Models';
import { filterTasks } from '../model/TaskLogic';
import { TaskCard } from '../components/TaskCard';
import { TaskEditor } from '../components/TaskEditor';

const FILTER_OPTIONS: number[] = [-1, Priority.High, Priority.Medium, Priority.Low];

@ComponentV2
export struct BoardView {
  @Param wide: boolean = true;
  @Local store: AppStore = AppStore.instance;
  @Local keyword: string = '';
  @Local priorityFilter: number = -1;
  @Local editorOpen: boolean = false;
  @Local editing: TaskItem | undefined = undefined;
  @Local column: number = 0;
  @Local dropColumn: number = -1;

  openEditor(task: TaskItem | undefined): void {
    this.editing = task;
    this.editorOpen = true;
  }

  tasksOf(status: TaskStatus): TaskItem[] {
    return filterTasks(this.store.tasks, status, this.keyword, this.priorityFilter,
      (tag: string): string => this.store.tagName(tag));
  }

  private filterId(value: number): string {
    return value === -1 ? 'filter_all' : `filter_${value}`;
  }

  private pickFilter(value: number): void {
    this.priorityFilter = value;
  }

  private pickColumn(index: number): void {
    this.column = index;
  }

  private onColumnDragEnter(status: TaskStatus): void {
    this.dropColumn = status;
  }

  private onColumnDragLeave(status: TaskStatus): void {
    if (this.dropColumn === status) {
      this.dropColumn = -1;
    }
  }

  private onColumnDrop(status: TaskStatus): void {
    this.dropColumn = -1;
    if (this.store.draggingId.length > 0) {
      this.store.moveTask(this.store.draggingId, status);
      this.store.draggingId = '';
    }
  }

  @Builder
  filterChip(value: number) {
    Text(value === -1 ? $r('app.string.board_filter_all') : this.store.priorityName(value))
      .fontSize(13)
      .height(32)
      .padding({ start: LengthMetrics.vp(16), end: LengthMetrics.vp(16) })
      .borderRadius(16)
      .textAlign(TextAlign.Center)
      .backgroundColor(this.priorityFilter === value ? $r('app.color.brand') : $r('app.color.bg_card'))
      .fontColor(this.priorityFilter === value ? $r('app.color.on_brand') : $r('app.color.text_primary'))
      .id(this.filterId(value))
      .onClick(() => this.pickFilter(value))
  }

  @Builder
  filterChips() {
    Row({ space: 8 }) {
      ForEach(FILTER_OPTIONS, (value: number) => {
        this.filterChip(value);
      }, (value: number) => `${value}-${this.priorityFilter === value}`)
    }
  }

  @Builder
  statusChip(index: number) {
    Text(this.store.statusName(index))
      .fontSize(13)
      .height(32)
      .padding({ start: LengthMetrics.vp(16), end: LengthMetrics.vp(16) })
      .borderRadius(16)
      .textAlign(TextAlign.Center)
      .backgroundColor(this.column === index ? $r('app.color.brand') : $r('app.color.bg_card'))
      .fontColor(this.column === index ? $r('app.color.on_brand') : $r('app.color.text_primary'))
      .id(`column_${index}`)
      .onClick(() => this.pickColumn(index))
  }

  @Builder
  columnView(status: TaskStatus) {
    Column({ space: 12 }) {
      Row({ space: 8 }) {
        Text(this.store.statusName(status))
          .fontSize(15)
          .fontWeight(FontWeight.Medium)
          .fontColor($r('app.color.text_primary'))
        Text(this.tasksOf(status).length.toString())
          .fontSize(12)
          .fontColor($r('app.color.text_secondary'))
          .padding({ start: LengthMetrics.vp(8), end: LengthMetrics.vp(8) })
          .borderRadius(8)
          .backgroundColor($r('app.color.bg_card'))
          .id(`board_count_${status}`)
      }
      .width('100%')
      .padding({ start: LengthMetrics.vp(4), end: LengthMetrics.vp(4) })

      if (this.tasksOf(status).length === 0) {
        Text($r('app.string.board_drop_hint'))
          .fontSize(13)
          .fontColor($r('app.color.text_secondary'))
          .width('100%')
          .textAlign(TextAlign.Center)
          .padding({ top: 32 })
      } else {
        List({ space: 10 }) {
          ForEach(this.tasksOf(status), (item: TaskItem) => {
            ListItem() {
              TaskCard({ task: item, onEdit: (task: TaskItem) => this.openEditor(task) })
            }
          }, (item: TaskItem) => JSON.stringify(item))
        }
        .width('100%')
        .layoutWeight(1)
        .scrollBar(BarState.Off)
        .edgeEffect(EdgeEffect.Spring)
      }
    }
    .alignItems(HorizontalAlign.Start)
    .width('100%')
    .height('100%')
    .padding(12)
    .borderRadius(16)
    .backgroundColor(this.dropColumn === status ? $r('app.color.brand_soft') : $r('app.color.bg_soft'))
    .id(`board_column_${status}`)
    .onDragEnter(() => {
      this.onColumnDragEnter(status);
    })
    .onDragLeave(() => {
      this.onColumnDragLeave(status);
    })
    .onDrop(() => {
      this.onColumnDrop(status);
    })
  }

  @Builder
  wideColumns() {
    Row({ space: 16 }) {
      Column() {
        this.columnView(TaskStatus.Todo)
      }
      .layoutWeight(1)
      .height('100%')

      Column() {
        this.columnView(TaskStatus.Doing)
      }
      .layoutWeight(1)
      .height('100%')

      Column() {
        this.columnView(TaskStatus.Done)
      }
      .layoutWeight(1)
      .height('100%')
    }
    .width('100%')
    .layoutWeight(1)
    .alignItems(VerticalAlign.Top)
  }

  @Builder
  narrowColumns() {
    Column({ space: 12 }) {
      Row({ space: 8 }) {
        ForEach(STATUS_NAMES, (_label: string, index: number) => {
          this.statusChip(index);
        }, (label: string, index: number) => `${label}-${this.column === index}`)
      }

      Column() {
        ForEach([this.column], (status: number) => {
          this.columnView(status as TaskStatus);
        }, (status: number) => `${status}`)
      }
      .layoutWeight(1)
      .width('100%')
    }
    .layoutWeight(1)
    .width('100%')
    .alignItems(HorizontalAlign.Start)
  }

  @Builder
  editorSheet() {
    TaskEditor({
      task: this.editing,
      onClose: () => {
        this.editorOpen = false;
      }
    })
  }

  @Builder
  searchField() {
    Search({ value: this.keyword, placeholder: $r('app.string.board_search_hint') })
      .id('board_search')
      .height(40)
      .width('100%')
      .backgroundColor($r('app.color.bg_card'))
      .onChange((value: string) => {
        this.keyword = value;
      })
  }

  build() {
    Column({ space: 16 }) {
      Row() {
        Text($r('app.string.board_title'))
          .fontSize(26)
          .fontWeight(FontWeight.Bold)
          .fontColor($r('app.color.text_primary'))
        Blank()
        Button($r('app.string.core_task_new'))
          .id('add_task')
          .height(38)
          .backgroundColor($r('app.color.brand'))
          .fontColor($r('app.color.on_brand'))
          .onClick(() => this.openEditor(undefined))
      }
      .width('100%')

      if (this.wide) {
        Row({ space: 12 }) {
          Column() {
            this.searchField()
          }
          .layoutWeight(1)
          .constraintSize({ maxWidth: 280 })

          this.filterChips()
        }
        .width('100%')
      } else {
        Column({ space: 12 }) {
          this.searchField()

          this.filterChips()
        }
        .alignItems(HorizontalAlign.Start)
        .width('100%')
      }

      if (this.wide) {
        this.wideColumns()
      } else {
        this.narrowColumns()
      }
    }
    .alignItems(HorizontalAlign.Start)
    .width('100%')
    .height('100%')
    .padding(24)
    .bindSheet(this.editorOpen, this.editorSheet(), {
      height: SheetSize.FIT_CONTENT,
      preferType: this.wide ? SheetType.CENTER : SheetType.BOTTOM,
      showClose: true,
      backgroundColor: $r('app.color.bg_card'),
      onWillDisappear: () => {
        this.editorOpen = false;
      }
    })
  }
}
