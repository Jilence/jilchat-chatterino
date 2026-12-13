// SPDX-FileCopyrightText: 2026 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#include "widgets/helper/JiltvGpuDecorations.hpp"

#include "providers/jiltv/JiltvGpuPaint.hpp"
#include "util/DebugCount.hpp"
#include "widgets/helper/JiltvAtlasPacking.hpp"

#include <QCanvasPainter>
#include <QFile>
#include <QHash>
#include <rhi/qrhi.h>
#include <rhi/qshader.h>

#include <algorithm>
#include <array>
#include <cstring>
#include <vector>

namespace chatterino::jiltv {

namespace {

constexpr int PADDING = 2;
constexpr int TARGET_SIDE = 1024;
constexpr int STATICS_SIDE = 1024;
constexpr int LUT_ROWS = 256;
constexpr int PARAM_WIDTH = GPU_PARAM_WIDTH;
constexpr int MAX_JOBS = 256;
constexpr int FLOATS_PER_VERTEX = 5;

QShader loadShader(const QString &name)
{
    QFile file(name);
    if (!file.open(QIODevice::ReadOnly))
    {
        return {};
    }
    return QShader::fromSerialized(file.readAll());
}

}  // namespace

struct GpuDecorationRenderer::Private {
    QCanvasPainter *canvas = nullptr;
    QRhi *rhi = nullptr;
    bool failed = false;

    QRhiTexture *target = nullptr;
    QRhiTextureRenderTarget *renderTarget = nullptr;
    QRhiRenderPassDescriptor *renderPass = nullptr;
    QCanvasImage targetImage;
    QRhiTexture *statics = nullptr;
    QRhiTexture *luts = nullptr;
    QRhiTexture *params = nullptr;
    QRhiBuffer *vertices = nullptr;
    QRhiBuffer *uniforms = nullptr;
    QRhiSampler *sampler = nullptr;
    QRhiShaderResourceBindings *bindings = nullptr;
    QRhiGraphicsPipeline *pipeline = nullptr;

    GpuDecorationPlanner planner{STATICS_SIDE, LUT_ROWS, MAX_JOBS};
    AtlasPacking slots{TARGET_SIDE};
    std::vector<QRect> jobSlots;

    bool create()
    {
        target = rhi->newTexture(QRhiTexture::RGBA8, {TARGET_SIDE, TARGET_SIDE},
                                 1, QRhiTexture::RenderTarget);
        statics = rhi->newTexture(QRhiTexture::RGBA8,
                                  {STATICS_SIDE, STATICS_SIDE});
        luts = rhi->newTexture(QRhiTexture::RGBA8, {GPU_LUT_SIZE, LUT_ROWS});
        params = rhi->newTexture(QRhiTexture::RGBA32F, {PARAM_WIDTH, MAX_JOBS});
        if (!target->create() || !statics->create() || !luts->create() ||
            !params->create())
        {
            return false;
        }
        renderTarget = rhi->newTextureRenderTarget({target});
        renderPass = renderTarget->newCompatibleRenderPassDescriptor();
        renderTarget->setRenderPassDescriptor(renderPass);
        if (!renderTarget->create())
        {
            return false;
        }
        vertices = rhi->newBuffer(QRhiBuffer::Dynamic, QRhiBuffer::VertexBuffer,
                                  MAX_JOBS * 6 * FLOATS_PER_VERTEX * 4);
        uniforms = rhi->newBuffer(QRhiBuffer::Dynamic,
                                  QRhiBuffer::UniformBuffer, 16);
        sampler = rhi->newSampler(QRhiSampler::Nearest, QRhiSampler::Nearest,
                                  QRhiSampler::None,
                                  QRhiSampler::ClampToEdge,
                                  QRhiSampler::ClampToEdge);
        if (!vertices->create() || !uniforms->create() || !sampler->create())
        {
            return false;
        }
        bindings = rhi->newShaderResourceBindings();
        const auto stages = QRhiShaderResourceBinding::VertexStage |
                            QRhiShaderResourceBinding::FragmentStage;
        bindings->setBindings({
            QRhiShaderResourceBinding::uniformBuffer(0, stages, uniforms),
            QRhiShaderResourceBinding::sampledTexture(
                1, QRhiShaderResourceBinding::FragmentStage, statics, sampler),
            QRhiShaderResourceBinding::sampledTexture(
                2, QRhiShaderResourceBinding::FragmentStage, luts, sampler),
            QRhiShaderResourceBinding::sampledTexture(
                3, QRhiShaderResourceBinding::FragmentStage, params, sampler),
        });
        if (!bindings->create())
        {
            return false;
        }
        const auto vertex =
            loadShader(QStringLiteral(":/shaders/jiltvdecoration.vert.qsb"));
        const auto fragment =
            loadShader(QStringLiteral(":/shaders/jiltvdecoration.frag.qsb"));
        if (!vertex.isValid() || !fragment.isValid())
        {
            return false;
        }
        pipeline = rhi->newGraphicsPipeline();
        pipeline->setShaderStages({{QRhiShaderStage::Vertex, vertex},
                                   {QRhiShaderStage::Fragment, fragment}});
        QRhiVertexInputLayout layout;
        layout.setBindings({{FLOATS_PER_VERTEX * 4}});
        layout.setAttributes({
            {0, 0, QRhiVertexInputAttribute::Float4, 0},
            {0, 1, QRhiVertexInputAttribute::Float, 4 * 4},
        });
        pipeline->setVertexInputLayout(layout);
        pipeline->setShaderResourceBindings(bindings);
        pipeline->setRenderPassDescriptor(renderPass);
        if (!pipeline->create())
        {
            return false;
        }
        targetImage = canvas->addImage(target,
                                       QCanvasPainter::ImageFlag::Premultiplied);
        return !targetImage.isNull();
    }

    void release()
    {
        if (canvas && !targetImage.isNull())
        {
            canvas->removeImage(targetImage);
        }
        targetImage = {};
        for (QRhiResource *r : std::initializer_list<QRhiResource *>{
                 pipeline, bindings, sampler, uniforms, vertices, renderTarget,
                 renderPass, params, luts, statics, target})
        {
            if (r)
            {
                r->deleteLater();
            }
        }
        pipeline = nullptr;
        bindings = nullptr;
        sampler = nullptr;
        uniforms = nullptr;
        vertices = nullptr;
        renderTarget = nullptr;
        renderPass = nullptr;
        params = nullptr;
        luts = nullptr;
        statics = nullptr;
        target = nullptr;
        planner.clear();
        jobSlots.clear();
    }

};

GpuDecorationRenderer::GpuDecorationRenderer()
    : d_(std::make_unique<Private>())
{
}

GpuDecorationRenderer::~GpuDecorationRenderer()
{
    this->clear();
}

bool GpuDecorationRenderer::supports(QRhi *rhi)
{
    return rhi != nullptr && rhi->backend() == QRhi::D3D11 &&
           gpuDecorationsEnabled();
}

void GpuDecorationRenderer::begin(QCanvasPainter *canvas, QRhi *rhi)
{
    if (d_->canvas != canvas || d_->rhi != rhi)
    {
        d_->release();
        d_->canvas = canvas;
        d_->rhi = rhi;
        d_->failed = false;
    }
    d_->planner.begin();
    d_->jobSlots.clear();
    d_->slots = AtlasPacking(TARGET_SIDE);
}

std::optional<GpuDecorationRenderer::Slot> GpuDecorationRenderer::add(
    const std::shared_ptr<const GpuFrame> &frame)
{
    if (d_->failed || !supports(d_->rhi) || !frame || !frame->name)
    {
        return std::nullopt;
    }
    if (!d_->target)
    {
        if (!d_->create())
        {
            d_->release();
            d_->failed = true;
            return std::nullopt;
        }
    }
    const auto before = d_->planner.jobs().size();
    const auto job = d_->planner.add(frame);
    if (!job)
    {
        return std::nullopt;
    }
    if (static_cast<size_t>(*job) < before)
    {
        if (d_->jobSlots[*job].isEmpty())
        {
            return std::nullopt;
        }
        return Slot{d_->targetImage,
                    d_->jobSlots[*job].topLeft() + QPoint(PADDING, PADDING)};
    }
    const auto slot = d_->slots.insert(frame->name->crop +
                                       QSize(2 * PADDING, 2 * PADDING));
    if (!slot)
    {
        // keeps job indices aligned; the job renders off-target
        d_->jobSlots.push_back({});
        return std::nullopt;
    }
    d_->jobSlots.push_back(*slot);
    return Slot{d_->targetImage, slot->topLeft() + QPoint(PADDING, PADDING)};
}

void GpuDecorationRenderer::render(QRhiCommandBuffer *commands)
{
    const auto &jobs = d_->planner.jobs();
    if (jobs.empty() || !d_->target || commands == nullptr)
    {
        return;
    }
    auto *updates = d_->rhi->nextResourceUpdateBatch();
    for (const auto &[at, image] : d_->planner.takeStaticUploads())
    {
        QRhiTextureSubresourceUploadDescription upload(image);
        upload.setDestinationTopLeft(at);
        updates->uploadTexture(d_->statics,
                               {QRhiTextureUploadEntry(0, 0, upload)});
    }
    for (const auto &[at, image] : d_->planner.takeLutUploads())
    {
        QRhiTextureSubresourceUploadDescription upload(image);
        upload.setDestinationTopLeft(at);
        updates->uploadTexture(d_->luts, {QRhiTextureUploadEntry(0, 0, upload)});
    }

    const auto jobCount = static_cast<int>(jobs.size());
    std::vector<float> params;
    d_->planner.writeParams(params);
    std::vector<float> vertices;
    vertices.reserve(size_t{6} * FLOATS_PER_VERTEX * jobCount);
    for (int j = 0; j < jobCount; ++j)
    {
        const auto &slot = d_->jobSlots[j];
        if (slot.isEmpty())
        {
            continue;
        }
        const auto &name = *jobs[j].frame->name;
        // slot incl. padding: target pixels and crop pixels
        const float x0 = float(slot.x());
        const float y0 = float(slot.y());
        const float x1 = float(slot.x() + slot.width());
        const float y1 = float(slot.y() + slot.height());
        const float l0 = -PADDING;
        const float t0 = -PADDING;
        const float l1 = float(name.crop.width() + PADDING);
        const float t1 = float(name.crop.height() + PADDING);
        const std::array<std::array<float, 4>, 6> corners{{
            {x0, y0, l0, t0},
            {x1, y0, l1, t0},
            {x0, y1, l0, t1},
            {x1, y0, l1, t0},
            {x1, y1, l1, t1},
            {x0, y1, l0, t1},
        }};
        for (const auto &c : corners)
        {
            vertices.insert(vertices.end(), c.begin(), c.end());
            vertices.push_back(float(j));
        }
    }
    if (vertices.empty())
    {
        updates->release();
        return;
    }
    QRhiTextureSubresourceUploadDescription paramUpload(
        params.data(), static_cast<quint32>(params.size() * sizeof(float)));
    paramUpload.setSourceSize({PARAM_WIDTH, jobCount});
    updates->uploadTexture(d_->params,
                           {QRhiTextureUploadEntry(0, 0, paramUpload)});
    updates->updateDynamicBuffer(
        d_->vertices, 0, static_cast<quint32>(vertices.size() * sizeof(float)),
        vertices.data());
    const bool downward =
        d_->rhi->isYUpInFramebuffer() || !d_->rhi->isYUpInNDC();
    const std::array<float, 4> toNdc{
        2.F / TARGET_SIDE, (downward ? 2.F : -2.F) / TARGET_SIDE, -1.F,
        downward ? -1.F : 1.F};
    updates->updateDynamicBuffer(d_->uniforms, 0, sizeof(toNdc), toNdc.data());

    commands->beginPass(d_->renderTarget, Qt::transparent, {1.F, 0}, updates);
    commands->setGraphicsPipeline(d_->pipeline);
    commands->setViewport({0, 0, TARGET_SIDE, TARGET_SIDE});
    commands->setShaderResources();
    const QRhiCommandBuffer::VertexInput input(d_->vertices, 0);
    commands->setVertexInput(0, 1, &input);
    commands->draw(static_cast<quint32>(vertices.size() / FLOATS_PER_VERTEX));
    commands->endPass();
}

QRhiTexture *GpuDecorationRenderer::target() const
{
    return d_->target;
}

void GpuDecorationRenderer::clear()
{
    d_->release();
    d_->canvas = nullptr;
    d_->rhi = nullptr;
}

}  // namespace chatterino::jiltv
