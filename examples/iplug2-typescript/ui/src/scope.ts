/** The input (dim) and the output (bright) of the last 20 ms. */
export class Scope {
  private g: CanvasRenderingContext2D;
  private input: Float32Array = new Float32Array(0);
  private output: Float32Array = new Float32Array(0);
  private due = false;

  constructor(private canvas: HTMLCanvasElement) {
    this.g = canvas.getContext('2d')!;
  }

  show(input: Float32Array, output: Float32Array): void {
    this.input = input;
    this.output = output;
    this.redraw();
  }

  /** At most once per frame */
  redraw(): void {
    if (this.due) return;
    this.due = true;
    requestAnimationFrame(() => {
      this.due = false;
      this.draw();
    });
  }

  private draw(): void {
    const { canvas, g } = this, scale = window.devicePixelRatio || 1;
    const w = canvas.clientWidth, h = canvas.clientHeight;
    canvas.width = Math.round(w * scale);   // also clears it
    canvas.height = Math.round(h * scale);
    g.scale(scale, scale);
    g.lineJoin = 'round';
    g.lineWidth = 1;
    g.strokeStyle = 'rgba(255, 255, 255, 0.12)';
    g.beginPath();
    g.moveTo(0, h / 2);
    g.lineTo(w, h / 2);
    g.stroke();
    const trace = (data: Float32Array, color: string, width: number) => {
      if (data.length < 2) return;
      g.beginPath();
      data.forEach((v, i) => {
        const x = (i / (data.length - 1)) * w, y = h / 2 - Math.max(-1, Math.min(1, v)) * (h / 2 - 6);
        if (i) g.lineTo(x, y);
        else g.moveTo(x, y);
      });
      g.strokeStyle = color;
      g.lineWidth = width;
      g.stroke();
    };
    trace(this.input, 'rgba(152, 160, 176, 0.6)', 1.5);
    trace(this.output, '#ffb454', 2);
  }
}
