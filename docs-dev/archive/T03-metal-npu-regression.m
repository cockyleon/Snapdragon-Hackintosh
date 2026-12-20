#import <Foundation/Foundation.h>
#import <Metal/Metal.h>
#import <MetalPerformanceShadersGraph/MetalPerformanceShadersGraph.h>
#include <math.h>
#include <time.h>

int main(int argc, char **argv) {
    @autoreleasepool {
        int side = argc > 1 ? atoi(argv[1]) : 32;
        int channels = argc > 2 ? atoi(argv[2]) : 64;
        int layers = argc > 3 ? atoi(argv[3]) : 6;
        if (side < 1 || side > 128 || channels<1 || channels>512 || layers<1 || layers>32) return 2;
        int n = side*side*channels;
        id<MTLDevice> device=MTLCreateSystemDefaultDevice();
        id<MTLCommandQueue> queue=[device newCommandQueue];
        if (!queue) return 3;
        printf("device=%s shape=%dx%dx%d layers=%d\n",device.name.UTF8String,side,side,channels,layers);
        NSArray *shape=@[@1,@(side),@(side),@(channels)];
        MPSGraph *graph=[MPSGraph new];
        MPSGraphTensor *input=[graph placeholderWithShape:shape name:@"input"];
        MPSGraphTensor *output=input;
        MPSGraphConvolution2DOpDescriptor *desc=[MPSGraphConvolution2DOpDescriptor
            descriptorWithStrideInX:1 strideInY:1 dilationRateInX:1 dilationRateInY:1 groups:1
            paddingStyle:MPSGraphPaddingStyleTF_VALID dataLayout:MPSGraphTensorNamedDataLayoutNHWC
            weightsLayout:MPSGraphTensorNamedDataLayoutHWIO];
        int shift=0;
        for (int layer=0; layer<layers; layer++) {
            NSMutableData *data=[NSMutableData dataWithLength:channels*channels*sizeof(float)];
            float *weights=(float *)data.mutableBytes;
            int offset=layer+1;
            for(int c=0;c<channels;c++) weights[((c+offset)%channels)*channels+c]=1.0f;
            shift=(shift+offset)%channels;
            MPSGraphTensor *w=[graph constantWithData:data shape:@[@1,@1,@(channels),@(channels)] dataType:MPSDataTypeFloat32];
            output=[graph convolution2DWithSourceTensor:output weightsTensor:w descriptor:desc name:nil];
        }
        id<MTLBuffer> src=[device newBufferWithLength:n*sizeof(float) options:MTLResourceStorageModeShared];
        id<MTLBuffer> dst=[device newBufferWithLength:n*sizeof(float) options:MTLResourceStorageModeShared];
        MPSGraphTensorData *x=[[MPSGraphTensorData alloc] initWithMTLBuffer:src shape:shape dataType:MPSDataTypeFloat32];
        MPSGraphTensorData *y=[[MPSGraphTensorData alloc] initWithMTLBuffer:dst shape:shape dataType:MPSDataTypeFloat32];
        float *a=(float *)src.contents, *b=(float *)dst.contents;
        MPSGraphExecutionDescriptor *execution=[MPSGraphExecutionDescriptor new];
        execution.waitUntilCompleted=YES;
        for(int run=0;run<8;run++) {
            for(int i=0;i<n;i++) {
                a[i]=((i*37+run*19)%251-125)/128.0f;
                b[i]=NAN;
            }
            uint64_t start=clock_gettime_nsec_np(CLOCK_MONOTONIC_RAW);
            if (getenv("TEST_SYNC")) {
                [graph runWithMTLCommandQueue:queue feeds:@{input:x} targetOperations:nil resultsDictionary:@{output:y}];
            } else {
                [graph runAsyncWithMTLCommandQueue:queue feeds:@{input:x} targetOperations:nil resultsDictionary:@{output:y} executionDescriptor:execution];
            }
            double ms=(clock_gettime_nsec_np(CLOCK_MONOTONIC_RAW)-start)*1e-6;
            int errors=0;
            for(int i=0;i<n;i++){
                float expected=a[i-i%channels+(i+shift)%channels];
                if (b[i]!=expected) errors++;
            }
            printf("iteration=%d elapsed_ms=%.3f checked=%d errors=%d\n",run,ms,n,errors);
            fflush(stdout);
            if(errors) return 4;
        }
    }
    return 0;
}
