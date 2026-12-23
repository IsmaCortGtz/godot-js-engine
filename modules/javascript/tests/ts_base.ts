export default class TSBase extends Node {
    public label: string;

    constructor() {
        super();
        this.label = "Hi from TS";
    }

    public get_greeting(): string {
        return this.label;
    }
}
