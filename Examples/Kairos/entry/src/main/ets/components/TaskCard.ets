import { AppStore } from '../model/AppStore';
import { PRIORITY_NAMES, TaskItem, TaskStatus, priorityColor } from '../model/Models';

@ComponentV2
export struct TaskCard {
  @Require @Param task: TaskItem;
  @Event onEdit: (task: TaskItem) => void = () => {};
  @Local store: AppStore = AppStore.instance;

  private isDone(): boolean {
    return this.task.status === TaskStatus.Done;
  }

  private titleColor(): Resource {
    return this.isDone() ? $r('app.color.text_secondary') : $r('app.color.text_primary');
  }

  private titleDecoration(): TextDecorationType {
    return this.isDone() ? TextDecorationType.LineThrough : TextDecorationType.None;
  }

  private forwardLabel(): string {
    return this.task.status === TaskStatus.Todo ? '开始' : '完成';
  }

  private goBack(): void {
    this.store.moveTask(this.task.id, this.task.status - 1);
  }

  private goForward(): void {
    this.store.moveTask(this.task.id, this.task.status + 1);
  }

  private deleteSelf(): void {
    this.store.removeTask(this.task.id);
  }

  build() {
    Column({ space: 8 }) {
      Row({ space: 8 }) {
        Text(PRIORITY_NAMES[this.task.priority] + '优先')
          .fontSize(11)
          .fontColor(priorityColor(this.task.priority))
          .padding({ left: 8, right: 8, top: 2, bottom: 2 })
          .borderRadius(8)
          .border({ width: 1, color: priorityColor(this.task.priority) })
        Text(this.task.tag)
          .fontSize(11)
          .fontColor($r('app.color.text_secondary'))
          .padding({ left: 8, right: 8, top: 2, bottom: 2 })
          .borderRadius(8)
          .backgroundColor($r('app.color.bg_soft'))
        Blank()
        if (this.task.focusMinutes > 0) {
          Text(`${this.task.focusMinutes} 分钟`)
            .fontSize(11)
            .fontColor($r('app.color.brand'))
        }
      }
      .width('100%')

      Text(this.task.title)
        .fontSize(15)
        .fontWeight(FontWeight.Medium)
        .fontColor(this.titleColor())
        .decoration({ type: this.titleDecoration() })
        .maxLines(2)
        .textOverflow({ overflow: TextOverflow.Ellipsis })

      if (this.task.note.length > 0) {
        Text(this.task.note)
          .fontSize(12)
          .fontColor($r('app.color.text_secondary'))
          .maxLines(2)
          .textOverflow({ overflow: TextOverflow.Ellipsis })
      }

      Row({ space: 8 }) {
        if (this.task.status !== TaskStatus.Todo) {
          Button('后退')
            .id(`back_${this.task.id}`)
            .height(28)
            .fontSize(12)
            .padding({ left: 12, right: 12 })
            .backgroundColor($r('app.color.bg_soft'))
            .fontColor($r('app.color.text_primary'))
            .onClick(() => this.goBack())
        }
        if (this.task.status !== TaskStatus.Done) {
          Button(this.forwardLabel())
            .id(`forward_${this.task.id}`)
            .height(28)
            .fontSize(12)
            .padding({ left: 12, right: 12 })
            .backgroundColor($r('app.color.brand_soft'))
            .fontColor($r('app.color.brand'))
            .onClick(() => this.goForward())
        }
        Blank()
        Button('删除')
          .id(`delete_${this.task.id}`)
          .height(28)
          .fontSize(12)
          .padding({ left: 12, right: 12 })
          .backgroundColor(Color.Transparent)
          .fontColor($r('app.color.danger'))
          .onClick(() => this.deleteSelf())
      }
      .width('100%')
    }
    .alignItems(HorizontalAlign.Start)
    .width('100%')
    .padding(14)
    .borderRadius(12)
    .backgroundColor($r('app.color.bg_card'))
    .shadow({ radius: 6, color: '#14000000', offsetY: 2 })
    .id(`task_${this.task.id}`)
    .onClick(() => this.onEdit(this.task))
    .draggable(true)
    .onDragStart(() => {
      this.store.draggingId = this.task.id;
    })
  }
}
