@ComponentV2
export struct StatCard {
  @Require @Param caption: ResourceStr;
  @Require @Param amount: string;
  @Param unit: ResourceStr = '';
  @Param hint: ResourceStr = '';
  @Param accent: ResourceColor = $r('app.color.brand');

  private hintText(): ResourceStr {
    return this.hint === '' ? ' ' : this.hint;
  }

  build() {
    Column({ space: 8 }) {
      Row({ space: 8 }) {
        Row() {}
          .width(8)
          .height(8)
          .borderRadius(4)
          .backgroundColor(this.accent)
        Text(this.caption)
          .fontSize(13)
          .fontColor($r('app.color.text_secondary'))
          .maxLines(1)
          .textOverflow({ overflow: TextOverflow.Ellipsis })
      }
      .width('100%')

      Row({ space: 4 }) {
        Text(this.amount)
          .fontSize(28)
          .fontWeight(FontWeight.Bold)
          .fontColor($r('app.color.text_primary'))
        if (this.unit !== '') {
          Text(this.unit)
            .fontSize(13)
            .fontColor($r('app.color.text_secondary'))
            .margin({ bottom: 4 })
        }
      }
      .alignItems(VerticalAlign.Bottom)

      Text(this.hintText())
        .fontSize(12)
        .fontColor($r('app.color.text_secondary'))
        .maxLines(1)
        .textOverflow({ overflow: TextOverflow.Ellipsis })
        .width('100%')
    }
    .alignItems(HorizontalAlign.Start)
    .width('100%')
    .backgroundColor($r('app.color.bg_card'))
    .borderRadius(16)
    .padding(20)
  }
}
