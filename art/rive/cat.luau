-- Body and tail are separate paintings. The back rises. The tail tip
-- sways sideways on a slower clock, and its base stays put.

local COLS = 16
local ROWS = 14
local BOX_W = 156
local BOX_H = 133
local BREATH = 1.12
local TAIL = 2.24
local RISE = 12
local SWAY = 10

type Cat = {
	body: Image?,
	tail: Image?,
	sampler: ImageSampler?,
	vertices: VertexBuffer?,
	uvs: VertexBuffer?,
	triangles: TriangleBuffer?,
	time: number,
}

local function smooth(edge0: number, edge1: number, x: number): number
	local t = math.clamp((x - edge0) / (edge1 - edge0), 0, 1)
	return t * t * (3 - 2 * t)
end

local function grid(tris: TriangleBuffer, uvs: VertexBuffer)
	for j = 0, ROWS - 2 do
		for i = 0, COLS - 2 do
			local a = j * COLS + i
			tris:add(a, a + 1, a + COLS)
			tris:add(a + 1, a + COLS + 1, a + COLS)
		end
	end
	for j = 0, ROWS - 1 do
		for i = 0, COLS - 1 do
			uvs:add(Vector.xy(i / (COLS - 1), j / (ROWS - 1)))
		end
	end
end

function init(self: Cat, context: Context): boolean
	self.body = context:image("body")
	self.tail = context:image("tail")
	self.sampler = ImageSampler("clamp", "clamp", "bilinear")
	self.vertices = VertexBuffer()
	self.uvs = VertexBuffer()
	self.triangles = TriangleBuffer()
	self.time = 0
	local tris = self.triangles
	local uvs = self.uvs
	if tris and uvs then
		grid(tris, uvs)
	end
	return self.body ~= nil and self.tail ~= nil
end

function advance(self: Cat, seconds: number): boolean
	self.time += seconds
	return true
end

local function rise_of(time: number): number
	local t = time % BREATH
	if t < 0.22 then
		return 0
	elseif t < 0.42 then
		return smooth(0.22, 0.42, t) * RISE
	elseif t < 0.81 then
		return RISE
	else
		return (1 - smooth(0.81, BREATH, t)) * RISE
	end
end

local function deform(vertices: VertexBuffer, time: number, kind: string)
	local rise = rise_of(time)
	local sway = math.sin(time * math.pi * 2 / TAIL) * SWAY
	vertices:reset()
	for j = 0, ROWS - 1 do
		for i = 0, COLS - 1 do
			local u = i / (COLS - 1)
			local v = j / (ROWS - 1)
			local x = u * BOX_W
			local y = v * BOX_H
			if kind == "body" then
				local back = smooth(0.46, 0.68, u) * (1 - smooth(0.00, 0.40, v))
				if u < 0.42 then
					back = 0
				end
				y -= rise * back
			else
				local tip = smooth(0.78, 0.96, v)
				x += sway * tip
			end
			vertices:add(Vector.xy(x, y))
		end
	end
end

function draw(self: Cat, renderer: Renderer)
	local body = self.body
	local tail = self.tail
	local sampler = self.sampler
	local vertices = self.vertices
	local uvs = self.uvs
	local triangles = self.triangles
	if not body or not tail or not sampler or not vertices or not uvs or not triangles then
		return
	end
	deform(vertices, self.time, "body")
	renderer:drawImageMesh(body, sampler, vertices, uvs, triangles, "srcOver", 1)
	deform(vertices, self.time, "tail")
	renderer:drawImageMesh(tail, sampler, vertices, uvs, triangles, "srcOver", 1)
end

return function(): Node<Cat>
	return {
		body = nil,
		tail = nil,
		sampler = nil,
		vertices = nil,
		uvs = nil,
		triangles = nil,
		time = 0,
		init = init,
		advance = advance,
		draw = draw,
	}
end
