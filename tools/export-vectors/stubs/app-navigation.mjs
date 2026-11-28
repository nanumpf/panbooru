// Stand-in for SvelteKit's `$app/navigation` while exporting vectors.
export const counter = { invalidated: 0 };
export async function invalidateAll() {
	counter.invalidated += 1;
}
