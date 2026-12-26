import { LengthMetrics } from '@kit.ArkUI';
import { AppStore } from '../model/AppStore';
import { TaskItem, TaskStatus, priorityColor } from '../model/Models';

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

  private forwardLabel(): Resource {
    return this.task.status === TaskStatus.Todo ? $r('app.string.core_start') : $r('app.string.core_complete');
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
        Text($r('app.string.core_priority_badge', this.store.priorityName(this.task.priority)))
          .fontSize(11)
          .fontColor(priorityColor(this.task.priority))
          .padding({ start: LengthMetrics.vp(8), end: LengthMetrics.vp(8),
            top: LengthMetrics.vp(2), bottom: LengthMetrics.vp(2) })
          .borderRadius(8)
          .border({ width: 1, color: priorityColor(this.task.priority) })
        Text(this.store.tagName(this.task.tag))
          .fontSize(11)
          .fontColor($r('app.color.text_secondary'))
          .padding({ start: LengthMetrics.vp(8), end: LengthMetrics.vp(8),
            top: LengthMetrics.vp(2), bottom: LengthMetrics.vp(2) })
          .borderRadius(8)
          .backgroundColor($r('app.color.bg_soft'))
        Blank()
        if (this.task.focusMinutes > 0) {
          Text($r('app.string.core_minutes', this.task.focusMinutes))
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
          Button($r('app.string.core_back'))
            .id(`back_${this.task.id}`)
            .height(28)
            .fontSize(12)
            .padding({ start: LengthMetrics.vp(12), end: LengthMetrics.vp(12) })
            .backgroundColor($r('app.color.bg_soft'))
            .fontColor($r('app.color.text_primary'))
            .onClick(() => this.goBack())
        }
        if (this.task.status !== TaskStatus.Done) {
          Button(this.forwardLabel())
            .id(`forward_${this.task.id}`)
            .height(28)
            .fontSize(12)
            .padding({ start: LengthMetrics.vp(12), end: LengthMetrics.vp(12) })
            .backgroundColor($r('app.color.brand_soft'))
            .fontColor($r('app.color.brand'))
            .onClick(() => this.goForward())
        }
        Blank()
        Button($r('app.string.core_delete'))
          .id(`delete_${this.task.id}`)
          .height(28)
          .fontSize(12)
          .padding({ start: LengthMetrics.vp(12), end: LengthMetrics.vp(12) })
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
