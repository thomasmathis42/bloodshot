#include <libavfilter/avfilter.h>
#include <libavfilter/buffersrc.h>
#include <libavfilter/buffersink.h>
static AVFilterGraph *graph;
static AVFilterContext *src, *sink;
static int filter_thread_count(void) {
    const char *v = getenv("BS_FILTER_THREADS");
    if (!v || v[0] == '\0') return 6;
    char *end = NULL;
    long n = strtol(v, &end, 10);
    if (!end || *end != '\0' || n < 1 || n > 64) return -1;
    return (int)n;
}
static void graph_reset(void) {
    if (graph) avfilter_graph_free(&graph);
    src = NULL;
    sink = NULL;
}
static int graph_init(int w,int h) {
    int threads = filter_thread_count();
    if (threads < 1) return -1;
    graph_reset();
    char desc[160];
    snprintf(desc,sizeof desc,"video_size=%dx%d:pix_fmt=bgra:time_base=1/60:pixel_aspect=0/1:frame_rate=60/1",w,h);
    graph=avfilter_graph_alloc();
    if (!graph) return -1;
    graph->nb_threads=threads;
    AVFilterContext *scale,*fmt,*tag;
    if (avfilter_graph_create_filter(&src,avfilter_get_by_name("buffer"),"in",desc,NULL,graph)<0 ||
        avfilter_graph_create_filter(&scale,avfilter_get_by_name("scale"),"scale","out_color_matrix=bt709:out_range=tv:flags=accurate_rnd+full_chroma_int",NULL,graph)<0 ||
        avfilter_graph_create_filter(&fmt,avfilter_get_by_name("format"),"fmt","nv12",NULL,graph)<0 ||
        avfilter_graph_create_filter(&tag,avfilter_get_by_name("setparams"),"tag","range=tv:color_primaries=bt709:color_trc=bt709:colorspace=bt709",NULL,graph)<0 ||
        avfilter_graph_create_filter(&sink,avfilter_get_by_name("buffersink"),"out",NULL,NULL,graph)<0 ||
        avfilter_link(src,0,scale,0)<0 || avfilter_link(scale,0,fmt,0)<0 ||
        avfilter_link(fmt,0,tag,0)<0 || avfilter_link(tag,0,sink,0)<0 ||
        avfilter_graph_config(graph,NULL)<0) {
        graph_reset();
        return -1;
    }
    return 0;
}
static void borrowed(void *ctx,uint8_t *p) { (void)ctx; (void)p; }
static int convert(const unsigned char *pixels,AVFrame *out,int w,int h,int64_t pts) {
    AVFrame *in=av_frame_alloc();
    if (!in) return -1;
    in->width=w; in->height=h; in->format=AV_PIX_FMT_BGRA; in->pts=pts; in->duration=1;
    in->data[0]=(unsigned char *)pixels;
    in->linesize[0]=4*w;
    in->buf[0]=av_buffer_create(in->data[0],4*w*h,borrowed,NULL,AV_BUFFER_FLAG_READONLY);
    int rc=in->buf[0]?av_buffersrc_add_frame(src,in):-1;
    av_frame_free(&in);
    if (rc<0) return rc;
    av_frame_unref(out);
    return av_buffersink_get_frame(sink,out);
}
