const fs = require('node:fs');
const path = require('node:path');
const { performance } = require('node:perf_hooks');

const [outputDirectory, dependencyDirectory] = process.argv.slice(2);
if (!outputDirectory || !dependencyDirectory) {
    throw new Error('Usage: node notation_render.cjs OUTPUT_DIRECTORY DEPENDENCY_DIRECTORY');
}

const entry = require.resolve('verovio', { paths: [path.resolve(dependencyDirectory)] });
const verovio = require(entry);

verovio.module.onRuntimeInitialized = () => {
    const toolkit = new verovio.toolkit();
    toolkit.setOptions({ inputFrom: 'musicxml', adjustPageHeight: true, footer: 'none' });

    for (const name of ['conductor', 'clarinet']) {
        const source = fs.readFileSync(path.join(outputDirectory, `${name}.musicxml`), 'utf8');
        const started = performance.now();
        if (!toolkit.loadData(source) || toolkit.getPageCount() !== 1) {
            throw new Error(`${name} did not render as a single-page score`);
        }

        const svg = toolkit.renderToSVG(1);
        const expectedStaves = name === 'conductor' ? 4 : 2;
        const staveCount = (svg.match(/class="staff"/g) || []).length;
        if (!svg.includes('01:00:58;00') || staveCount !== expectedStaves) {
            throw new Error(`${name} SVG lost timecode or staves (${staveCount})`);
        }
        if (name === 'clarinet') {
            const firstNote = toolkit.getMEI().match(/<note\b[^>]*>/)?.[0];
            if (!firstNote?.includes('pname="d"') || !firstNote.includes('oct="4"')) {
                throw new Error('The rendered clarinet part lost its initial written D4');
            }
        }

        const duration = performance.now() - started;
        fs.writeFileSync(path.join(outputDirectory, `${name}.svg`), svg);
        console.log(`${name}: ${duration.toFixed(2)} ms, ${staveCount} measure staves`);
    }
    toolkit.destroy();
};
