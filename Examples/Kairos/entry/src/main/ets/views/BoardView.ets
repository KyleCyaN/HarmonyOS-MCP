import { AppStore } from '../model/AppStore';
import { STATUS_NAMES, TaskItem, TaskStatus } from '../model/Models';
import { filterTasks } from '../model/TaskLogic';
import { TaskCard } from '../components/TaskCard';
import { TaskEditor } from '../components/TaskEditor';

interface FilterOption {
  label: string;
  value: number;
}

const FILTER_OPTIONS: FilterOption[] = [
  { label: '全部', value: -1 },
  { label: '高', value: 2 },
  { label: '中', value: 1 },
  { label: '低', value: 0 }
];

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
    return filterTasks(this.store.tasks, status, this.keyword, this.priorityFilter);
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
  filterChip(label: string, value: number) {
    Text(label)
      .fontSize(13)
      .height(32)
      .padding({ left: 16, right: 16 })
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
      ForEach(FILTER_OPTIONS, (option: FilterOption) => {
        this.filterChip(option.label, option.value);
      }, (option: FilterOption) => `${option.value}-${this.priorityFilter === option.value}`)
    }
  }

  @Builder
  statusChip(label: string, index: number) {
    Text(label)
      .fontSize(13)
      .height(32)
      .padding({ left: 16, right: 16 })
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
        Text(STATUS_NAMES[status])
          .fontSize(15)
          .fontWeight(FontWeight.Medium)
          .fontColor($r('app.color.text_primary'))
        Text(this.tasksOf(status).length.toString())
          .fontSize(12)
          .fontColor($r('app.color.text_secondary'))
          .padding({ left: 8, right: 8 })
          .borderRadius(8)
          .backgroundColor($r('app.color.bg_card'))
          .id(`board_count_${status}`)
      }
      .width('100%')
      .padding({ left: 4, right: 4 })

      if (this.tasksOf(status).length === 0) {
        Text('拖动任务到这里')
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
        ForEach(STATUS_NAMES, (label: string, index: number) => {
          this.statusChip(label, index);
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

  build() {
    Column({ space: 16 }) {
      Row() {
        Text('任务看板')
          .fontSize(26)
          .fontWeight(FontWeight.Bold)
          .fontColor($r('app.color.text_primary'))
        Blank()
        Button('新建任务')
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
            Search({ value: this.keyword, placeholder: '搜索标题、备注或标签' })
              .id('board_search')
              .height(40)
              .width('100%')
              .backgroundColor($r('app.color.bg_card'))
              .onChange((value: string) => {
                this.keyword = value;
              })
          }
          .width(280)

          this.filterChips()
        }
        .width('100%')
      } else {
        Column({ space: 12 }) {
          Search({ value: this.keyword, placeholder: '搜索标题、备注或标签' })
            .id('board_search')
            .height(40)
            .width('100%')
            .backgroundColor($r('app.color.bg_card'))
            .onChange((value: string) => {
              this.keyword = value;
            })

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
